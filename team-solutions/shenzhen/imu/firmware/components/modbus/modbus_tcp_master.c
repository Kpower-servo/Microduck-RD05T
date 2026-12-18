/// @file  modbus_tcp_master.c
/// @brief Modbus TCP 主站（客户端）实现。
#include "modbus_tcp_master.h"
#include "modbus.h"
#include "modbus_rtu.h"
#include "base.h"

#include <stdlib.h>
#include <string.h>

_Static_assert(MODBUS_TCP_BUFFER_SIZE >= (MODBUS_TCP_MBAP_SIZE + 5U),
               "MODBUS_TCP_BUFFER_SIZE cannot hold a fixed TCP request");

/// @brief 从打包后的 Modbus 字节数组中取出一个线圈位。
#define MODBUS_COIL_GET(pdu, i) \
    U8_GET_FIELD((pdu)[(i) / 8U], 7U - ((i) % 8U), 1U)
/// @brief 在打包后的 Modbus 字节数组中设置一个线圈位。
#define MODBUS_COIL_SET(pdu, i, val) \
    U8_SET_FIELD((pdu)[(i) / 8U], 7U - ((i) % 8U), 1U, (val) ? 1U : 0U)

/// @brief 校验 TCP 主站执行描述符。
/// @param execute [in] 本次调用有效的借用请求描述符。
/// @return 描述符符合 TCP 协议及本地缓冲区限制时返回 true。
static bool _modbus_tcp_master_execute_valid(const struct modbus_execute *execute)
{
    switch (execute->cmd)
    {
    case MODBUS_READ_COIL:
    case MODBUS_READ_INPUT_COIL:
        return (execute->len >= 1U) &&
               (execute->len <= MODBUS_MAX_READ_COILS) &&
               (((uint32_t)execute->addr + (uint32_t)execute->len) <=
                0x10000UL) &&
               ((MODBUS_TCP_MBAP_SIZE + 2U +
                 (((uint32_t)execute->len + 7U) / 8U)) <=
                MODBUS_TCP_BUFFER_SIZE);
    case MODBUS_READ_REGS:
    case MODBUS_READ_INPUT_REGS:
        return (execute->len >= 1U) &&
               (execute->len <= MODBUS_MAX_READ_REGS) &&
               (((uint32_t)execute->addr + (uint32_t)execute->len) <=
                0x10000UL) &&
               ((MODBUS_TCP_MBAP_SIZE + 2U +
                 ((uint32_t)execute->len * 2U)) <=
                MODBUS_TCP_BUFFER_SIZE);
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
               ((MODBUS_TCP_MBAP_SIZE + 6U +
                 (((uint32_t)execute->len + 7U) / 8U)) <=
                MODBUS_TCP_BUFFER_SIZE);
    case MODBUS_WRITE_MUL_REGS:
        return (execute->len >= 1U) &&
               (execute->len <= MODBUS_MAX_WRITE_REGS) &&
               (((uint32_t)execute->addr + (uint32_t)execute->len) <=
                0x10000UL) &&
               ((MODBUS_TCP_MBAP_SIZE + 6U +
                 ((uint32_t)execute->len * 2U)) <=
                MODBUS_TCP_BUFFER_SIZE);
    case MODBUS_READ_WRITE_REGS:
        return (execute->read_len >= 1U) &&
               (execute->read_len <= MODBUS_MAX_RW_READ_REGS) &&
               (execute->write_len >= 1U) &&
               (execute->write_len <= MODBUS_MAX_RW_WRITE_REGS) &&
               (((uint32_t)execute->read_addr +
                 (uint32_t)execute->read_len) <= 0x10000UL) &&
               (((uint32_t)execute->write_addr +
                 (uint32_t)execute->write_len) <= 0x10000UL) &&
               ((10U + ((uint32_t)execute->write_len * 2U)) <=
                MODBUS_TCP_MAX_PDU_SIZE) &&
               ((MODBUS_TCP_MBAP_SIZE + 10U +
                 ((uint32_t)execute->write_len * 2U)) <=
                MODBUS_TCP_BUFFER_SIZE) &&
               ((MODBUS_TCP_MBAP_SIZE + 2U +
                 ((uint32_t)execute->read_len * 2U)) <=
                MODBUS_TCP_BUFFER_SIZE);
    default:
        return false;
    }
}

/// @brief 构造当前活动请求的 PDU 并通过 TCP 发送。
/// @param self [in,out] 提供活动请求及发送缓冲的主站。
/// @return 成功返回 0，编码或发送失败时返回 `errno.h` 错误码。
static error_t _modbus_tcp_master_send(modbus_tcp_master_t self)
{
    struct modbus_execute *execute = &self->execute;
    union modbus_tcp_pdu_buffer *pdu =
        (union modbus_tcp_pdu_buffer *)(void *)
            &self->buffer.bytes[MODBUS_TCP_MBAP_SIZE];
    uint32_t pdu_len;

    switch (execute->cmd)
    {
    case MODBUS_READ_COIL:
    case MODBUS_READ_INPUT_COIL:
    case MODBUS_READ_REGS:
    case MODBUS_READ_INPUT_REGS:
    {
        struct modbus_tcp_read_request_wire *request = &pdu->read_request;

        *request = (struct modbus_tcp_read_request_wire){
            .function = (uint8_t)execute->cmd,
            .address = CPU_TO_BE16(execute->addr),
            .quantity = CPU_TO_BE16(execute->len),
        };
        pdu_len = sizeof(*request);
        break;
    }

    case MODBUS_WRITE_SINGLE_COIL:
    {
        struct modbus_tcp_write_single_wire *request = &pdu->write_single;

        *request = (struct modbus_tcp_write_single_wire){
            .function = (uint8_t)execute->cmd,
            .address = CPU_TO_BE16(execute->addr),
            .value = CPU_TO_BE16((*execute->data != 0U) ? 0xFF00U : 0x0000U),
        };
        pdu_len = sizeof(*request);
        break;
    }

    case MODBUS_WRITE_SINGLE_REG:
    {
        struct modbus_tcp_write_single_wire *request = &pdu->write_single;

        *request = (struct modbus_tcp_write_single_wire){
            .function = (uint8_t)execute->cmd,
            .address = CPU_TO_BE16(execute->addr),
            .value = CPU_TO_BE16(*execute->data),
        };
        pdu_len = sizeof(*request);
        break;
    }

    case MODBUS_WRITE_MUL_COILS:
    {
        const uint16_t byte_cnt = (uint16_t)((execute->len + 7U) / 8U);
        struct modbus_tcp_write_multiple_wire *request = &pdu->write_multiple;

        *request = (struct modbus_tcp_write_multiple_wire){
            .function = (uint8_t)execute->cmd,
            .address = CPU_TO_BE16(execute->addr),
            .quantity = CPU_TO_BE16(execute->len),
            .byte_count = (uint8_t)byte_cnt,
        };

        (void)memset(request->data, 0, byte_cnt);
        for (uint32_t i = 0; i < execute->len; i++)
        {
            MODBUS_COIL_SET(request->data, i, (bool)execute->data[i]);
        }
        pdu_len = sizeof(*request) + byte_cnt;
        break;
    }

    case MODBUS_WRITE_MUL_REGS:
    {
        struct modbus_tcp_write_multiple_registers_wire *request =
            &pdu->write_multiple_registers;

        *request = (struct modbus_tcp_write_multiple_registers_wire){
            .function = (uint8_t)execute->cmd,
            .address = CPU_TO_BE16(execute->addr),
            .quantity = CPU_TO_BE16(execute->len),
            .byte_count = (uint8_t)(execute->len * 2U),
        };

        for (uint32_t i = 0; i < execute->len; i++)
        {
            request->data[i] = CPU_TO_BE16(execute->data[i]);
        }
        pdu_len = sizeof(*request) + ((uint32_t)execute->len * 2U);
        break;
    }

    case MODBUS_READ_WRITE_REGS:
    {
        struct modbus_tcp_read_write_wire *request = &pdu->read_write;

        *request = (struct modbus_tcp_read_write_wire){
            .function = (uint8_t)execute->cmd,
            .read_address = CPU_TO_BE16(execute->read_addr),
            .read_quantity = CPU_TO_BE16(execute->read_len),
            .write_address = CPU_TO_BE16(execute->write_addr),
            .write_quantity = CPU_TO_BE16(execute->write_len),
            .byte_count = (uint8_t)(execute->write_len * 2U),
        };

        for (uint32_t i = 0; i < execute->write_len; i++)
        {
            request->data[i] = CPU_TO_BE16(execute->write_data[i]);
        }
        pdu_len = sizeof(*request) + ((uint32_t)execute->write_len * 2U);
        break;
    }

    default:
        return EINVAL;
    }

    return modbus_tcp_send(self->config.on_send, &self->buffer,
                           self->active_transaction_id, execute->id,
                           &self->buffer.bytes[MODBUS_TCP_MBAP_SIZE], pdu_len);
}

/// @brief 分析一个完整的响应，并准备与之匹配的完成结果。
/// @param frame [in] 完整帧，仅在本次回调期间被借用。
/// @param frame_len [in] 完整 ADU 的长度，单位字节。
/// @param ctx [in,out] 提供给流解析器的主站实例。
static void _modbus_tcp_master_analysis(const union modbus_tcp_buffer *frame,
                                        uint32_t frame_len,
                                        void *ctx)
{
    modbus_tcp_master_t self = (modbus_tcp_master_t)ctx;
    const struct modbus_tcp_mbap_wire *header = &frame->mbap;
    const union modbus_tcp_pdu_buffer *pdu =
        (const union modbus_tcp_pdu_buffer *)(const void *)
            &frame->bytes[MODBUS_TCP_MBAP_SIZE];
    uint16_t pdu_length;
    uint8_t cmd;
    uint8_t exception_cmd;
    struct modbus_execute *execute = &self->execute;
    error_t result = 0;

    if (!self->has_execute || frame_len < MODBUS_TCP_MBAP_SIZE)
    {
        return;
    }

    if (BE16_TO_CPU(header->protocol_id) != MODBUS_TCP_PROTOCOL_ID)
    {
        return;
    }

    pdu_length = BE16_TO_CPU(header->length);
    if (pdu_length < 2U || pdu_length > (MODBUS_TCP_MAX_PDU_SIZE + 1U))
    {
        return;
    }
    if ((uint32_t)(MODBUS_TCP_MBAP_SIZE + pdu_length - 1U) != frame_len)
    {
        return;
    }

    if (BE16_TO_CPU(header->transaction_id) != self->active_transaction_id)
    {
        return;
    }

    if (header->unit_id != execute->id)
    {
        return;
    }

    cmd = pdu->function.function;

    /* 异常响应使用第 7 位，加上一个字节的异常码。 */
    if (U8_GET_FIELD(cmd, 0U, 1U) != 0U)
    {
        result = EINVAL;
        if (pdu_length != 3U)
        {
            goto done;
        }
        {
            const struct modbus_tcp_exception_wire *exception = &pdu->exception;

            exception_cmd = (uint8_t)execute->cmd;
            U8_SET_FIELD(exception_cmd, 0U, 1U, 1U);
            if (exception->function == exception_cmd)
            {
                result = modbus_exception_to_errno(exception->exception);
            }
        }
        goto done;
    }

    if (cmd != execute->cmd)
    {
        result = EINVAL;
        goto done;
    }

    switch (cmd)
    {
    case MODBUS_READ_COIL:
    case MODBUS_READ_INPUT_COIL:
    {
        const uint8_t expected_byte_cnt =
            (uint8_t)((execute->len + 7U) / 8U);
        const struct modbus_tcp_read_response_wire *response;

        if (pdu_length != (uint16_t)(3U + expected_byte_cnt))
        {
            result = EINVAL;
            break;
        }
        response = &pdu->read_response;
        if (response->byte_count != expected_byte_cnt)
        {
            result = EINVAL;
            break;
        }
        if (!modbus_coil_padding_is_zero(response->data, execute->len))
        {
            result = EINVAL;
            break;
        }
        for (uint32_t i = 0; i < execute->len; i++)
        {
            execute->data[i] = MODBUS_COIL_GET(response->data, i);
        }
        break;
    }

    case MODBUS_READ_REGS:
    case MODBUS_READ_INPUT_REGS:
    {
        const uint8_t expected_byte_cnt = (uint8_t)(execute->len * 2U);
        const struct modbus_tcp_read_registers_response_wire *response;

        if (pdu_length != (uint16_t)(3U + expected_byte_cnt))
        {
            result = EINVAL;
            break;
        }
        response = &pdu->read_registers_response;
        if (response->byte_count != expected_byte_cnt)
        {
            result = EINVAL;
            break;
        }
        for (uint16_t i = 0; i < execute->len; i++)
        {
            execute->data[i] = BE16_TO_CPU(response->data[i]);
        }
        break;
    }

    case MODBUS_WRITE_SINGLE_COIL:
    {
        const struct modbus_tcp_write_single_wire *response;
        uint16_t expected_value;

        if (pdu_length != 6U)
        {
            result = EINVAL;
            break;
        }
        response = &pdu->write_single;
        if (BE16_TO_CPU(response->address) != execute->addr)
        {
            result = EINVAL;
            break;
        }
        expected_value = (*execute->data != 0U) ? 0xFF00U : 0x0000U;
        if (BE16_TO_CPU(response->value) != expected_value)
        {
            result = EINVAL;
            break;
        }
        break;
    }

    case MODBUS_WRITE_SINGLE_REG:
    {
        const struct modbus_tcp_write_single_wire *response;

        if (pdu_length != 6U)
        {
            result = EINVAL;
            break;
        }
        response = &pdu->write_single;
        if (BE16_TO_CPU(response->address) != execute->addr)
        {
            result = EINVAL;
            break;
        }
        if (BE16_TO_CPU(response->value) != *execute->data)
        {
            result = EINVAL;
            break;
        }
        break;
    }

    case MODBUS_WRITE_MUL_COILS:
    {
        const struct modbus_tcp_write_response_wire *response;

        if (pdu_length != 6U)
        {
            result = EINVAL;
            break;
        }
        response = &pdu->write_response;
        if (BE16_TO_CPU(response->address) != execute->addr)
        {
            result = EINVAL;
            break;
        }
        if (BE16_TO_CPU(response->quantity) != execute->len)
        {
            result = EINVAL;
            break;
        }
        break;
    }

    case MODBUS_WRITE_MUL_REGS:
    {
        const struct modbus_tcp_write_response_wire *response;

        if (pdu_length != 6U)
        {
            result = EINVAL;
            break;
        }
        response = &pdu->write_response;
        if (BE16_TO_CPU(response->address) != execute->addr)
        {
            result = EINVAL;
            break;
        }
        if (BE16_TO_CPU(response->quantity) != execute->len)
        {
            result = EINVAL;
            break;
        }
        break;
    }

    case MODBUS_READ_WRITE_REGS:
    {
        const uint8_t expected_byte_cnt = (uint8_t)(execute->read_len * 2U);
        const struct modbus_tcp_read_registers_response_wire *response;

        if (pdu_length != (uint16_t)(3U + expected_byte_cnt))
        {
            result = EINVAL;
            break;
        }
        response = &pdu->read_registers_response;
        if (response->byte_count != expected_byte_cnt)
        {
            result = EINVAL;
            break;
        }
        for (uint16_t i = 0; i < execute->read_len; i++)
        {
            execute->read_data[i] = BE16_TO_CPU(response->data[i]);
        }
        break;
    }

    default:
        result = EINVAL;
        break;
    }

done:
    self->has_execute = false;
    self->interval = 0U;
    self->timeout = 0U;
    self->completion_result = result;
    self->completion_pending = true;
}

error_t modbus_tcp_master_init(modbus_tcp_master_t self,
                               const struct modbus_tcp_master_config *config)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(config != NULL, EINVAL);

    if ((config->on_send == NULL) || (config->on_disconnect == NULL))
    {
        return EINVAL;
    }

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;
    self->next_transaction_id = 1U;
    return 0;
}

modbus_tcp_master_t modbus_tcp_master_create(
    const struct modbus_tcp_master_config *config)
{
    modbus_tcp_master_t self;

    if (config == NULL)
    {
        return NULL;
    }
    self = (modbus_tcp_master_t)malloc(sizeof(struct modbus_tcp_master));
    if (self == NULL)
    {
        return NULL;
    }
    if (modbus_tcp_master_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t modbus_tcp_master_stop(modbus_tcp_master_t self)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    self->has_execute = false;
    self->rx_length = 0U;
    self->timeout = 0U;
    self->interval = 0U;
    self->completion_pending = false;
    self->stopped = true;
    return 0;
}

error_t modbus_tcp_master_delete(modbus_tcp_master_t *self)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(*self != NULL, EINVAL);

    (void)modbus_tcp_master_stop(*self);
    free(*self);
    *self = NULL;
    return 0;
}

uint32_t modbus_tcp_master_buffer_size(modbus_tcp_master_t self)
{
    if ((self == NULL) || self->stopped)
    {
        return 0U;
    }
    if (self->rx_length >= MODBUS_TCP_BUFFER_SIZE)
    {
        return 0U;
    }
    return (uint32_t)(MODBUS_TCP_BUFFER_SIZE - self->rx_length);
}

void *modbus_tcp_master_buffer_addr(modbus_tcp_master_t self)
{
    if (self == NULL)
    {
        return NULL;
    }
    if (self->stopped)
    {
        return NULL;
    }
    if (self->rx_length >= MODBUS_TCP_BUFFER_SIZE)
    {
        return NULL;
    }
    return &self->buffer.bytes[self->rx_length];
}

error_t modbus_tcp_master_on_step(modbus_tcp_master_t self, uint32_t elapsed_us)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    if (self->stopped)
    {
        return ENODEV;
    }
    if (!self->has_execute || (self->timeout == 0U))
    {
        return 0;
    }
    if (self->timeout > elapsed_us)
    {
        self->timeout -= elapsed_us;
        return 0;
    }

    self->timeout = 0U;
    self->interval = 0U;
    self->rx_length = 0U;
    self->has_execute = false;
    if (self->config.on_completion != NULL)
    {
        self->config.on_completion(self, ETIMEDOUT);
    }
    return 0;
}

error_t modbus_tcp_master_on_recv(modbus_tcp_master_t self, const void *data, uint32_t len)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT((data != NULL) || (len == 0U), EINVAL);

    error_t error;
    error_t completion_result;

    if (self->stopped)
    {
        return ENODEV;
    }
    error = modbus_tcp_recv(&self->buffer,
                            &self->rx_length,
                            MODBUS_TCP_BUFFER_SIZE,
                            data,
                            len,
                            _modbus_tcp_master_analysis,
                            self);
    if ((error == EINVAL) || (error == EMSGSIZE))
    {
        const bool completed = self->completion_pending;

        completion_result = self->completion_result;
        (void)modbus_tcp_master_stop(self);
        self->config.on_disconnect(self, error);
        if (completed && (self->config.on_completion != NULL))
        {
            self->config.on_completion(self, completion_result);
        }
        return error;
    }
    if (error != 0)
    {
        return error;
    }
    if (!self->completion_pending)
    {
        return 0;
    }

    completion_result = self->completion_result;
    self->completion_pending = false;
    if (self->config.on_completion != NULL)
    {
        self->config.on_completion(self, completion_result);
    }
    return 0;
}

error_t modbus_tcp_master_execution(modbus_tcp_master_t self,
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

    error_t err;

    if (!_modbus_tcp_master_execute_valid(execute))
    {
        return EINVAL;
    }
    if (self->stopped)
    {
        return ENODEV;
    }
    if (self->has_execute)
    {
        return EBUSY;
    }

    self->execute = *execute;
    self->has_execute = true;
    self->timeout = execute->timeout;
    self->rx_length = 0U;
    self->active_transaction_id = self->next_transaction_id;
    self->next_transaction_id++;
    err = _modbus_tcp_master_send(self);
    if (err != 0)
    {
        self->has_execute = false;
        self->timeout = 0U;
        return err;
    }
    return 0;
}
