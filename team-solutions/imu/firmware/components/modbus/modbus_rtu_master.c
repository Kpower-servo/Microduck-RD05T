/// @file  modbus_rtu_master.c
/// @brief Modbus RTU 主站实现。

#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "modbus_rtu_master.h"
#include "modbus.h"
#include "base.h"

_Static_assert(MODBUS_RTU_BUFFER_SIZE >= 8U,
               "MODBUS_RTU_BUFFER_SIZE cannot hold a fixed RTU frame");
_Static_assert(MODBUS_RTU_BUFFER_SIZE <= UINT16_MAX,
               "MODBUS_RTU_BUFFER_SIZE exceeds the RTU CRC length domain");

/// @brief 从打包后的 Modbus 字节数组中取出一个线圈位。
#define MODBUS_COIL_GET(pdu, i) \
    U8_GET_FIELD((pdu)[(i) / 8U], 7U - ((i) % 8U), 1U)
/// @brief 在打包后的 Modbus 字节数组中设置一个线圈位。
#define MODBUS_COIL_SET(pdu, i, val) \
    U8_SET_FIELD((pdu)[(i) / 8U], 7U - ((i) % 8U), 1U, (val) ? 1U : 0U)

/// @brief 编码并发送当前活动的请求描述符。
/// @param self [in,out] 发送其已校验活动请求的主站。
/// @return 成功返回 0，活动命令不受支持时返回 `EINVAL`。
static error_t _modbus_rtu_master_request(modbus_rtu_master_t self);
/// @brief 校验并解码当前活动请求对应的已缓冲响应。
/// @param self [in,out] 提供缓冲区中响应及借出输出缓冲的主站。
/// @return 完成时返回 0，帧无关或不完整时返回 `EAGAIN`，其余情况返回
///         `errno.h` 协议错误或异常结果。
static error_t _modbus_rtu_master_analysis(modbus_rtu_master_t self);

/// @brief 累加经过时间（饱和处理）并报告新的到期边沿。
/// @param timer [in,out] 剩余定时器值，单位微秒。
/// @param elapsed_us [in] 经过的时间，单位微秒。
/// @return 仅当非零定时器在本次调用中到期时返回 true。
static bool _modbus_rtu_master_timer_elapsed(uint32_t *timer, uint32_t elapsed_us)
{
    if (*timer == 0U)
    {
        return false;
    }
    if (*timer > elapsed_us)
    {
        *timer -= elapsed_us;
        return false;
    }

    *timer = 0U;
    return true;
}

/// @brief 在恰好调用一次完成回调之前清除事务状态。
/// @param self [in,out] 其活动事务被完成的主站。
/// @param result [in] 传递给可选钩子的终态 `errno.h` 结果。
static void _modbus_rtu_master_complete(modbus_rtu_master_t self,
                                        error_t result)
{
    self->has_execute = false;
    self->length = 0U;
    self->timeout = 0U;
    self->interval = 0U;
    if (self->config.on_completion != NULL)
    {
        self->config.on_completion(self, result);
    }
}

/// @brief 校验命令数量、缓冲区与地址范围。
/// @param execute [in] 本次调用有效的借用请求描述符。
/// @return 描述符符合 RTU 协议及本地缓冲区限制时返回 true。
static bool _modbus_rtu_master_execute_valid(const struct modbus_execute *execute)
{
    if (execute->id > 247U)
    {
        return false;
    }
    if (execute->id == 0U)
    {
        switch (execute->cmd)
        {
        case MODBUS_WRITE_SINGLE_COIL:
        case MODBUS_WRITE_SINGLE_REG:
        case MODBUS_WRITE_MUL_COILS:
        case MODBUS_WRITE_MUL_REGS:
            break;
        default:
            return false;
        }
    }

    switch (execute->cmd)
    {
    case MODBUS_READ_COIL:
    case MODBUS_READ_INPUT_COIL:
        return (execute->len >= 1U) &&
               (execute->len <= MODBUS_MAX_READ_COILS) &&
               (((uint32_t)execute->addr + (uint32_t)execute->len) <=
                0x10000UL) &&
               ((5U + (((uint32_t)execute->len + 7U) / 8U)) <=
                MODBUS_RTU_BUFFER_SIZE);
    case MODBUS_READ_REGS:
    case MODBUS_READ_INPUT_REGS:
        return (execute->len >= 1U) &&
               (execute->len <= MODBUS_MAX_READ_REGS) &&
               (((uint32_t)execute->addr + (uint32_t)execute->len) <=
                0x10000UL) &&
               ((5U + ((uint32_t)execute->len * 2U)) <=
                MODBUS_RTU_BUFFER_SIZE);
    case MODBUS_WRITE_SINGLE_COIL:
    case MODBUS_WRITE_SINGLE_REG:
        return (execute->len == 1U) &&
               (((uint32_t)execute->addr + (uint32_t)execute->len) <=
                0x10000UL);
    case MODBUS_WRITE_MUL_COILS:
        return (execute->len >= 1U) &&
               (execute->len <= MODBUS_MAX_WRITE_COILS) &&
               (((uint32_t)execute->addr + (uint32_t)execute->len) <=
                0x10000UL) &&
               ((9U + (((uint32_t)execute->len + 7U) / 8U)) <=
                MODBUS_RTU_BUFFER_SIZE);
    case MODBUS_WRITE_MUL_REGS:
        return (execute->len >= 1U) &&
               (execute->len <= MODBUS_MAX_WRITE_REGS) &&
               (((uint32_t)execute->addr + (uint32_t)execute->len) <=
                0x10000UL) &&
               ((9U + ((uint32_t)execute->len * 2U)) <=
                MODBUS_RTU_BUFFER_SIZE);
    case MODBUS_READ_WRITE_REGS:
        return (execute->read_len >= 1U) &&
               (execute->read_len <= MODBUS_MAX_RW_READ_REGS) &&
               (execute->write_len >= 1U) &&
               (execute->write_len <= MODBUS_MAX_RW_WRITE_REGS) &&
               (((uint32_t)execute->read_addr +
                 (uint32_t)execute->read_len) <= 0x10000UL) &&
               (((uint32_t)execute->write_addr +
                 (uint32_t)execute->write_len) <= 0x10000UL) &&
               ((13U + ((uint32_t)execute->write_len * 2U)) <=
                MODBUS_RTU_BUFFER_SIZE) &&
               ((5U + ((uint32_t)execute->read_len * 2U)) <=
                MODBUS_RTU_BUFFER_SIZE);
    default:
        return false;
    }
}

static error_t _modbus_rtu_master_request(modbus_rtu_master_t self)
{
    uint32_t len;
    struct modbus_rtu_crc_wire *crc;
    union modbus_rtu_buffer *buffer = &self->buffer;
    struct modbus_execute *execute = &self->execute;

    switch (execute->cmd)
    {
    case MODBUS_READ_COIL:
    case MODBUS_READ_REGS:
    case MODBUS_READ_INPUT_COIL:
    case MODBUS_READ_INPUT_REGS:
        buffer->read_req.id = execute->id;
        buffer->read_req.cmd = (uint8_t)execute->cmd;
        buffer->read_req.addr = CPU_TO_BE16(execute->addr);
        buffer->read_req.len = CPU_TO_BE16(execute->len);
        len = offsetof(struct modbus_rtu_read_request_wire, crc);
        break;

    case MODBUS_WRITE_SINGLE_REG:
        buffer->write_single.id = execute->id;
        buffer->write_single.cmd = (uint8_t)execute->cmd;
        buffer->write_single.addr = CPU_TO_BE16(execute->addr);
        buffer->write_single.data = CPU_TO_BE16(*execute->data);
        len = offsetof(struct modbus_rtu_write_single_wire, crc);
        break;

    case MODBUS_WRITE_SINGLE_COIL:
        buffer->write_single.id = execute->id;
        buffer->write_single.cmd = (uint8_t)execute->cmd;
        buffer->write_single.addr = CPU_TO_BE16(execute->addr);
        buffer->write_single.data = CPU_TO_BE16(
            (*execute->data != 0U) ? 0xFF00U : 0x0000U);
        len = offsetof(struct modbus_rtu_write_single_wire, crc);
        break;

    case MODBUS_WRITE_MUL_COILS:
        if ((((uint32_t)execute->len + 7U) / 8U + 9U) >
            MODBUS_RTU_BUFFER_SIZE)
        {
            return EINVAL;
        }
        buffer->write_mul_coil_req.id = execute->id;
        buffer->write_mul_coil_req.cmd = (uint8_t)execute->cmd;
        buffer->write_mul_coil_req.addr = CPU_TO_BE16(execute->addr);
        buffer->write_mul_coil_req.len = CPU_TO_BE16(execute->len);
        buffer->write_mul_coil_req.cnt =
            (uint8_t)((execute->len + 7U) / 8U);
        len = offsetof(struct modbus_rtu_write_multiple_coils_wire, data);
        for (uint32_t loop = 0; loop < execute->len; loop++)
        {
            if ((loop % 8U) == 0U)
            {
                buffer->write_mul_coil_req.data[loop / 8U] = 0U;
            }
            MODBUS_COIL_SET(buffer->write_mul_coil_req.data, loop,
                            (bool)execute->data[loop]);
        }
        len += buffer->write_mul_coil_req.cnt;
        break;

    case MODBUS_WRITE_MUL_REGS:
        if ((9U + ((uint32_t)execute->len * 2U)) > MODBUS_RTU_BUFFER_SIZE)
        {
            return EINVAL;
        }
        buffer->write_mul_regs_req.id = execute->id;
        buffer->write_mul_regs_req.cmd = (uint8_t)execute->cmd;
        buffer->write_mul_regs_req.addr = CPU_TO_BE16(execute->addr);
        buffer->write_mul_regs_req.len = CPU_TO_BE16(execute->len);
        buffer->write_mul_regs_req.cnt = (uint8_t)(execute->len * 2U);
        len = offsetof(struct modbus_rtu_write_multiple_registers_wire, data);
        for (uint32_t loop = 0; loop < execute->len; loop++)
        {
            buffer->write_mul_regs_req.data[loop] =
                CPU_TO_BE16(execute->data[loop]);
        }
        len += buffer->write_mul_regs_req.cnt;
        break;

    case MODBUS_READ_WRITE_REGS:
    {
        struct modbus_rtu_read_write_wire *request =
            (struct modbus_rtu_read_write_wire *)(void *)buffer->bytes;

        request->id = execute->id;
        request->cmd = (uint8_t)execute->cmd;
        request->read_addr = CPU_TO_BE16(execute->read_addr);
        request->read_len = CPU_TO_BE16(execute->read_len);
        request->write_addr = CPU_TO_BE16(execute->write_addr);
        request->write_len = CPU_TO_BE16(execute->write_len);
        request->cnt = (uint8_t)(execute->write_len * 2U);
        len = offsetof(struct modbus_rtu_read_write_wire, data);
        for (uint32_t loop = 0; loop < execute->write_len; loop++)
        {
            request->data[loop] = CPU_TO_BE16(execute->write_data[loop]);
        }
        len += request->cnt;
        break;
    }

    default:
        return EINVAL;
    }

    crc = (struct modbus_rtu_crc_wire *)(void *)&buffer->bytes[len];
    crc->crc = CPU_TO_LE16(modbus_crc(buffer->bytes, (uint16_t)len));
    self->config.on_send(buffer->bytes, len + sizeof(*crc));
    return 0;
}

static error_t _modbus_rtu_master_analysis(modbus_rtu_master_t self)
{
    uint16_t count;
    const struct modbus_rtu_crc_wire *crc;
    uint8_t exception_cmd;
    union modbus_rtu_buffer *buffer = &self->buffer;
    struct modbus_execute *execute = &self->execute;

    if (!self->has_execute)
    {
        return EINVAL;
    }
    if (self->length < 4U)
    {
        return EAGAIN;
    }

    crc = (const struct modbus_rtu_crc_wire *)(const void *)
        &buffer->bytes[self->length - sizeof(*crc)];
    if (execute->id != buffer->head.id)
    {
        return EAGAIN;
    }
    if (LE16_TO_CPU(crc->crc) !=
        modbus_crc(buffer->bytes,
                   (uint16_t)(self->length - sizeof(*crc))))
    {
        return EAGAIN;
    }
    exception_cmd = (uint8_t)execute->cmd;
    U8_SET_FIELD(exception_cmd, 0U, 1U, 1U);
    if ((buffer->head.cmd != execute->cmd) &&
        (buffer->head.cmd != exception_cmd))
    {
        return EINVAL;
    }

    if (U8_GET_FIELD(buffer->head.cmd, 0U, 1U) != 0U)
    {
        if (self->length != sizeof(buffer->error_res))
        {
            return EINVAL;
        }
        return modbus_exception_to_errno(buffer->error_res.error);
    }

    switch (buffer->head.cmd)
    {
    case MODBUS_READ_COIL:
    case MODBUS_READ_INPUT_COIL:
        count = (uint16_t)((execute->len + 7U) / 8U);
        if (self->length != (uint32_t)(count + 5U))
        {
            return EINVAL;
        }
        if (count != buffer->read_coil_res.cnt)
        {
            return EINVAL;
        }
        if (!modbus_coil_padding_is_zero(
                buffer->read_coil_res.data, execute->len))
        {
            return EINVAL;
        }
        for (uint32_t loop = 0; loop < execute->len; loop++)
        {
            execute->data[loop] = (uint16_t)MODBUS_COIL_GET(
                buffer->read_coil_res.data, loop);
        }
        break;

    case MODBUS_READ_REGS:
    case MODBUS_READ_INPUT_REGS:
        count = (uint16_t)(execute->len * 2U);
        if (self->length != (uint32_t)(count + 5U))
        {
            return EINVAL;
        }
        if (count != buffer->read_regs_res.cnt)
        {
            return EINVAL;
        }
        for (uint32_t loop = 0; loop < execute->len; loop++)
        {
            execute->data[loop] =
                BE16_TO_CPU(buffer->read_regs_res.data[loop]);
        }
        break;

    case MODBUS_WRITE_MUL_REGS:
    case MODBUS_WRITE_MUL_COILS:
        if (self->length != sizeof(buffer->write_mul_res))
        {
            return EINVAL;
        }
        if ((BE16_TO_CPU(buffer->write_mul_res.addr) != execute->addr) ||
            (BE16_TO_CPU(buffer->write_mul_res.len) != execute->len))
        {
            return EINVAL;
        }
        break;

    case MODBUS_WRITE_SINGLE_REG:
        if (self->length != sizeof(buffer->write_single))
        {
            return EINVAL;
        }
        if ((BE16_TO_CPU(buffer->write_single.addr) != execute->addr) ||
            (BE16_TO_CPU(buffer->write_single.data) != *execute->data))
        {
            return EINVAL;
        }
        break;

    case MODBUS_WRITE_SINGLE_COIL:
        if (self->length != sizeof(buffer->write_single))
        {
            return EINVAL;
        }
        if (BE16_TO_CPU(buffer->write_single.addr) != execute->addr)
        {
            return EINVAL;
        }
        {
            const uint16_t expected = (*execute->data != 0U) ? 0xFF00U : 0x0000U;
            if (BE16_TO_CPU(buffer->write_single.data) != expected)
            {
                return EINVAL;
            }
        }
        break;

    case MODBUS_READ_WRITE_REGS:
        count = (uint16_t)(execute->read_len * 2U);
        if (self->length != (uint32_t)(count + 5U))
        {
            return EINVAL;
        }
        if (count != buffer->read_regs_res.cnt)
        {
            return EINVAL;
        }
        for (uint32_t loop = 0; loop < execute->read_len; loop++)
        {
            execute->read_data[loop] =
                BE16_TO_CPU(buffer->read_regs_res.data[loop]);
        }
        break;

    default:
        return EINVAL;
    }

    return 0;
}

error_t modbus_rtu_master_init(modbus_rtu_master_t self,
                               const struct modbus_rtu_master_config *config)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(config != NULL, EINVAL);

    if ((config->interval == 0U) || (config->on_send == NULL))
    {
        return EINVAL;
    }

    memset(self, 0, sizeof(*self));
    self->config = *config;
    self->interval = 0U;
    return 0;
}

modbus_rtu_master_t modbus_rtu_master_create(
    const struct modbus_rtu_master_config *config)
{
    modbus_rtu_master_t self;

    if (config == NULL)
    {
        return NULL;
    }

    self = (modbus_rtu_master_t)malloc(sizeof(struct modbus_rtu_master));
    if (self == NULL)
    {
        return NULL;
    }
    if (modbus_rtu_master_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t modbus_rtu_master_stop(modbus_rtu_master_t self)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    self->has_execute = false;
    self->length = 0U;
    self->timeout = 0U;
    self->interval = 0U;
    return 0;
}

error_t modbus_rtu_master_delete(modbus_rtu_master_t *self)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(*self != NULL, EINVAL);

    (void)modbus_rtu_master_stop(*self);
    free(*self);
    *self = NULL;
    return 0;
}

uint32_t modbus_rtu_master_buffer_size(modbus_rtu_master_t self)
{
    if (self == NULL)
    {
        return 0U;
    }
    if (self->length >= sizeof(self->buffer))
    {
        return 0U;
    }
    return (uint32_t)(sizeof(self->buffer) - self->length);
}

void *modbus_rtu_master_buffer_addr(modbus_rtu_master_t self)
{
    if (self == NULL)
    {
        return NULL;
    }
    if (self->length >= sizeof(self->buffer))
    {
        return NULL;
    }
    return &self->buffer.bytes[self->length];
}

error_t modbus_rtu_master_on_step(modbus_rtu_master_t self, uint32_t elapsed_us)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    bool interval_expired;
    bool timeout_expired;
    error_t result;

    interval_expired =
        _modbus_rtu_master_timer_elapsed(&self->interval, elapsed_us);
    timeout_expired =
        _modbus_rtu_master_timer_elapsed(&self->timeout, elapsed_us);

    if (!interval_expired)
    {
        if (timeout_expired)
        {
            _modbus_rtu_master_complete(self, ETIMEDOUT);
        }
        return 0;
    }

    result = _modbus_rtu_master_analysis(self);
    self->length = 0U;
    self->interval = 0U;
    if ((result == EAGAIN) && !timeout_expired)
    {
        return 0;
    }

    _modbus_rtu_master_complete(self,
                                (result == EAGAIN) ? ETIMEDOUT : result);
    return 0;
}

error_t modbus_rtu_master_on_recv(modbus_rtu_master_t self, const void *data, uint32_t len)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT((data != NULL) || (len == 0U), EINVAL);

    if (!self->has_execute)
    {
        return 0;
    }
    if (self->execute.id == 0U)
    {
        return 0;
    }
    if (len > (MODBUS_RTU_BUFFER_SIZE - self->length))
    {
        _modbus_rtu_master_complete(self, EMSGSIZE);
        return EMSGSIZE;
    }
    if (len > 0U)
    {
        if (data != &self->buffer.bytes[self->length])
        {
            memcpy(&self->buffer.bytes[self->length], data, len);
        }
        self->length += len;
        self->interval = self->config.interval;
    }

    return 0;
}

error_t modbus_rtu_master_execution(modbus_rtu_master_t self,
                                    const struct modbus_execute *execute)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(execute != NULL, EINVAL);
    MODBUS_ASSERT((execute->cmd != MODBUS_READ_WRITE_REGS) ||
                      ((execute->read_data != NULL) &&
                       (execute->write_data != NULL)),
                  EINVAL);
    MODBUS_ASSERT((execute->cmd == MODBUS_READ_WRITE_REGS) ||
                      (execute->data != NULL),
                  EINVAL);

    bool broadcast;
    error_t err;

    if (!_modbus_rtu_master_execute_valid(execute))
    {
        return EINVAL;
    }
    if (self->has_execute)
    {
        return EBUSY;
    }

    self->execute = *execute;
    self->has_execute = true;
    broadcast = execute->id == 0U;
    self->timeout = execute->timeout;
    self->length = 0U;
    err = _modbus_rtu_master_request(self);
    if (err != 0)
    {
        self->has_execute = false;
        self->timeout = 0U;
        return err;
    }
    if (broadcast)
    {
        _modbus_rtu_master_complete(self, 0);
    }
    return 0;
}
