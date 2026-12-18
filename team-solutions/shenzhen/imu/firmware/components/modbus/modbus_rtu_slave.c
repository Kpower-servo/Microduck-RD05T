/// @file  modbus_rtu_slave.c
/// @brief Modbus RTU 从站实现。

#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "modbus_rtu_slave.h"
#include "modbus.h"
#include "base.h"

_Static_assert(MODBUS_RTU_BUFFER_SIZE >= 8U,
               "MODBUS_RTU_BUFFER_SIZE cannot hold a fixed RTU frame");
_Static_assert(MODBUS_RTU_BUFFER_SIZE <= UINT16_MAX,
               "MODBUS_RTU_BUFFER_SIZE exceeds the RTU CRC length domain");

/// @brief Modbus RTU 应用数据单元的最大长度，单位字节。
#define MODBUS_RTU_MAX_ADU_SIZE 256U

/// @brief 编码并发送 Modbus 异常响应。
/// @param self [in,out] 复用其当前请求缓冲区作为输出缓冲的从站。
/// @param exception [in] 写入响应 PDU 的 Modbus 异常码。
static void _modbus_rtu_slave_on_error(modbus_rtu_slave_t self, modbus_exception_t exception);
/// @brief 校验并执行一个已缓冲的 RTU 请求帧。
/// @param self [in,out] 处理其定界接收缓冲区的从站。
static void _modbus_rtu_slave_analysis(modbus_rtu_slave_t self);

static void _modbus_rtu_slave_on_error(modbus_rtu_slave_t self, modbus_exception_t exception)
{
    union modbus_rtu_buffer *buffer = &self->buffer;

    if (self->message.id == 0U)
    {
        return;
    }
    U8_SET_FIELD(buffer->error_res.cmd, 0U, 1U, 1U);
    buffer->error_res.error = (uint8_t)exception;
    buffer->error_res.crc =
        CPU_TO_LE16(modbus_crc(buffer->bytes, 3U));
    self->config.on_send(buffer->bytes, sizeof(buffer->error_res));
}

static void _modbus_rtu_slave_analysis(modbus_rtu_slave_t self)
{
    uint16_t len;
    uint16_t byte_cnt;
    modbus_exception_t err;
    const struct modbus_rtu_crc_wire *request_crc;
    struct modbus_rtu_crc_wire *response_crc;
    modbus_slave_t slave;
    union modbus_rtu_buffer *buffer = &self->buffer;

    if (self->length < 4U)
    {
        return;
    }
    if (self->length > MODBUS_RTU_MAX_ADU_SIZE)
    {
        return;
    }

    request_crc = (const struct modbus_rtu_crc_wire *)(const void *)
        &buffer->bytes[self->length - sizeof(*request_crc)];
    if (LE16_TO_CPU(request_crc->crc) !=
        modbus_crc(buffer->bytes,
                   (uint16_t)(self->length - sizeof(*request_crc))))
    {
        return;
    }

    self->message.id = buffer->head.id;
    if (self->message.id > 247U)
    {
        return;
    }
    slave = modbus_slave_find_node(&self->slave, self->message.id);
    if (slave == NULL)
    {
        return;
    }

    self->message.cmd = (modbus_cmd_t)buffer->head.cmd;
    self->message.addr = BE16_TO_CPU(buffer->head.addr);

    switch (self->message.cmd)
    {
    case MODBUS_READ_COIL:
    case MODBUS_READ_INPUT_COIL:
        if (self->message.id == 0U)
        {
            return;
        }
        if (self->length != sizeof(buffer->read_req))
        {
            return;
        }
        len = BE16_TO_CPU(buffer->read_req.len);
        if ((len == 0U) || (len > MODBUS_MAX_READ_COILS))
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (((uint32_t)self->message.addr + (uint32_t)len) > 0x10000UL)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
            return;
        }
        byte_cnt = (uint16_t)((len + 7U) / 8U);
        if ((byte_cnt > 0xFFU) || ((byte_cnt + 5U) > MODBUS_RTU_BUFFER_SIZE))
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (slave->on_read == NULL)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }
        buffer->read_coil_res.cnt = (uint8_t)byte_cnt;
        (void)memset(buffer->read_coil_res.data, 0, byte_cnt);
        self->message.request_addr = self->message.addr;
        self->message.request_len = len;
        for (uint32_t index = 0U; index < len; index++)
        {
            const uint32_t byte_index = index / 8U;
            const uint32_t bit_offset = 7U - (index % 8U);

            err = slave->on_read(&self->message);
            if (err != 0)
            {
                _modbus_rtu_slave_on_error(self, err);
                return;
            }
            U8_SET_FIELD(buffer->read_coil_res.data[byte_index], bit_offset, 1U,
                         (bool)self->message.data);
            self->message.addr++;
        }
        response_crc = (struct modbus_rtu_crc_wire *)(void *)
            &buffer->read_coil_res.data[buffer->read_coil_res.cnt];
        response_crc->crc = CPU_TO_LE16(modbus_crc(
            buffer->bytes,
            (uint16_t)((uint32_t)buffer->read_coil_res.cnt + 3U)));
        self->config.on_send(buffer->bytes,
                             (uint32_t)buffer->read_coil_res.cnt + 5U);
        return;

    case MODBUS_READ_REGS:
    case MODBUS_READ_INPUT_REGS:
        if (self->message.id == 0U)
        {
            return;
        }
        if (self->length != sizeof(buffer->read_req))
        {
            return;
        }
        len = BE16_TO_CPU(buffer->read_req.len);
        if ((len == 0U) || (len > MODBUS_MAX_READ_REGS))
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (((uint32_t)self->message.addr + (uint32_t)len) > 0x10000UL)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
            return;
        }
        if ((5U + ((uint32_t)len * 2U)) > MODBUS_RTU_BUFFER_SIZE)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (slave->on_read == NULL)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }
        buffer->read_regs_res.cnt = (uint8_t)(len * 2U);
        self->message.request_addr = self->message.addr;
        self->message.request_len = len;
        for (uint32_t index = 0U; index < len; index++)
        {
            err = slave->on_read(&self->message);
            if (err != 0)
            {
                _modbus_rtu_slave_on_error(self, err);
                return;
            }
            buffer->read_regs_res.data[index] =
                CPU_TO_BE16(self->message.data);
            self->message.addr++;
        }
        response_crc = (struct modbus_rtu_crc_wire *)(void *)
            &buffer->bytes[(uint32_t)buffer->read_regs_res.cnt + 3U];
        response_crc->crc = CPU_TO_LE16(modbus_crc(
            buffer->bytes,
            (uint16_t)((uint32_t)buffer->read_regs_res.cnt + 3U)));
        self->config.on_send(buffer->bytes,
                             (uint32_t)buffer->read_regs_res.cnt + 5U);
        return;

    case MODBUS_WRITE_SINGLE_COIL:
        if (self->length != sizeof(buffer->write_single))
        {
            return;
        }
        {
            const uint16_t coil_value =
                BE16_TO_CPU(buffer->write_single.data);
            if ((coil_value != 0xFF00U) && (coil_value != 0x0000U))
            {
                _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
                return;
            }
            if (slave->on_write == NULL)
            {
                _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
                return;
            }
            self->message.data = (coil_value == 0xFF00U) ? 1U : 0U;
        }
        self->message.request_addr = self->message.addr;
        self->message.request_len = 1U;
        err = slave->on_write(&self->message);
        if (err != 0)
        {
            _modbus_rtu_slave_on_error(self, err);
            return;
        }
        if (self->message.id != 0U)
        {
            self->config.on_send(buffer->bytes,
                                 sizeof(buffer->write_single));
        }
        return;

    case MODBUS_WRITE_MUL_COILS:
    {
        if (self->length < 9U)
        {
            return;
        }
        len = BE16_TO_CPU(buffer->write_mul_coil_req.len);
        byte_cnt = (uint16_t)((len + 7U) / 8U);
        if ((len == 0U) || (len > MODBUS_MAX_WRITE_COILS) ||
            (buffer->write_mul_coil_req.cnt != byte_cnt))
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (((uint32_t)self->message.addr + (uint32_t)len) > 0x10000UL)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
            return;
        }
        if (self->length !=
            (uint32_t)(9U + buffer->write_mul_coil_req.cnt))
        {
            return;
        }
        if (!modbus_coil_padding_is_zero(
                buffer->write_mul_coil_req.data, len))
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (slave->on_write == NULL)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }
        self->message.request_addr = self->message.addr;
        self->message.request_len = len;
        for (uint32_t index = 0U; index < len; index++)
        {
            const uint32_t byte_index = index / 8U;
            const uint32_t bit_offset = 7U - (index % 8U);

            self->message.data =
                U8_GET_FIELD(buffer->write_mul_coil_req.data[byte_index],
                             bit_offset, 1U);
            err = slave->on_write(&self->message);
            if (err != 0)
            {
                _modbus_rtu_slave_on_error(self, err);
                return;
            }
            self->message.addr++;
        }
        if (self->message.id != 0U)
        {
            buffer->write_mul_res.crc =
                CPU_TO_LE16(modbus_crc(buffer->bytes, 6U));
            self->config.on_send(buffer->bytes,
                                 sizeof(buffer->write_mul_res));
        }
        return;
    }

    case MODBUS_WRITE_SINGLE_REG:
        if (self->length != sizeof(buffer->write_single))
        {
            return;
        }
        if (slave->on_write == NULL)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }
        self->message.data = BE16_TO_CPU(buffer->write_single.data);
        self->message.request_addr = self->message.addr;
        self->message.request_len = 1U;
        err = slave->on_write(&self->message);
        if (err != 0)
        {
            _modbus_rtu_slave_on_error(self, err);
            return;
        }
        if (self->message.id != 0U)
        {
            self->config.on_send(buffer->bytes,
                                 sizeof(buffer->write_single));
        }
        return;

    case MODBUS_WRITE_MUL_REGS:
    {
        if (self->length < 9U)
        {
            return;
        }
        len = BE16_TO_CPU(buffer->write_mul_regs_req.len);
        if ((len == 0U) || (len > MODBUS_MAX_WRITE_REGS) ||
            (buffer->write_mul_regs_req.cnt != (uint8_t)(len * 2U)))
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (((uint32_t)self->message.addr + (uint32_t)len) > 0x10000UL)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
            return;
        }
        if (self->length !=
            (uint32_t)(9U + buffer->write_mul_regs_req.cnt))
        {
            return;
        }
        if (slave->on_write == NULL)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }
        self->message.request_addr = self->message.addr;
        self->message.request_len = len;
        for (uint32_t index = 0U; index < len; index++)
        {
            self->message.data =
                BE16_TO_CPU(buffer->write_mul_regs_req.data[index]);
            err = slave->on_write(&self->message);
            if (err != 0)
            {
                _modbus_rtu_slave_on_error(self, err);
                return;
            }
            self->message.addr++;
        }
        if (self->message.id != 0U)
        {
            buffer->write_mul_res.crc =
                CPU_TO_LE16(modbus_crc(buffer->bytes, 6U));
            self->config.on_send(buffer->bytes,
                                 sizeof(buffer->write_mul_res));
        }
        return;
    }

    case MODBUS_READ_WRITE_REGS:
    {
        const struct modbus_rtu_read_write_wire *request =
            (const struct modbus_rtu_read_write_wire *)(const void *)
                buffer->bytes;
        uint16_t read_addr;
        uint16_t write_addr;
        uint16_t write_len;
        uint8_t cnt;

        if (self->message.id == 0U)
        {
            return;
        }
        if (self->length <
            (offsetof(struct modbus_rtu_read_write_wire, data) + 2U))
        {
            return;
        }
        len = BE16_TO_CPU(request->read_len);
        write_len = BE16_TO_CPU(request->write_len);
        cnt = request->cnt;
        if ((len == 0U) || (len > MODBUS_MAX_RW_READ_REGS) ||
            (write_len == 0U) || (write_len > MODBUS_MAX_RW_WRITE_REGS))
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (cnt != (uint8_t)(write_len * 2U))
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (self->length != (uint32_t)(11U + cnt + 2U))
        {
            return;
        }
        if ((5U + ((uint32_t)len * 2U)) > MODBUS_RTU_BUFFER_SIZE)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }

        read_addr = BE16_TO_CPU(request->read_addr);
        write_addr = BE16_TO_CPU(request->write_addr);
        if (((uint32_t)read_addr + (uint32_t)len) > 0x10000UL ||
            ((uint32_t)write_addr + (uint32_t)write_len) > 0x10000UL)
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
            return;
        }
        if ((slave->on_read == NULL) || (slave->on_write == NULL))
        {
            _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }

        self->message.cmd = MODBUS_READ_WRITE_REGS;
        self->message.addr = write_addr;
        self->message.request_addr = write_addr;
        self->message.request_len = write_len;
        for (uint32_t index = 0U; index < write_len; index++)
        {
            self->message.data = BE16_TO_CPU(request->data[index]);
            err = slave->on_write(&self->message);
            if (err != 0)
            {
                _modbus_rtu_slave_on_error(self, err);
                return;
            }
            self->message.addr++;
        }

        buffer->read_regs_res.id = self->message.id;
        buffer->read_regs_res.cmd = MODBUS_READ_WRITE_REGS;
        buffer->read_regs_res.cnt = (uint8_t)(len * 2U);
        self->message.addr = read_addr;
        self->message.request_addr = read_addr;
        self->message.request_len = len;
        for (uint32_t index = 0U; index < len; index++)
        {
            err = slave->on_read(&self->message);
            if (err != 0)
            {
                _modbus_rtu_slave_on_error(self, err);
                return;
            }
            buffer->read_regs_res.data[index] =
                CPU_TO_BE16(self->message.data);
            self->message.addr++;
        }
        response_crc = (struct modbus_rtu_crc_wire *)(void *)
            &buffer->bytes[(uint32_t)buffer->read_regs_res.cnt + 3U];
        response_crc->crc = CPU_TO_LE16(modbus_crc(
            buffer->bytes,
            (uint16_t)((uint32_t)buffer->read_regs_res.cnt + 3U)));
        self->config.on_send(buffer->bytes,
                             (uint32_t)buffer->read_regs_res.cnt + 5U);
        return;
    }

    default:
        _modbus_rtu_slave_on_error(self, MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
        return;
    }
}

error_t modbus_rtu_slave_init(modbus_rtu_slave_t self,
                              const struct modbus_rtu_slave_config *config)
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
    (void)modbus_slave_root_init(&self->slave, config->on_read,
                                 config->on_write);
    return 0;
}

modbus_rtu_slave_t modbus_rtu_slave_create(
    const struct modbus_rtu_slave_config *config)
{
    modbus_rtu_slave_t self;

    if (config == NULL)
    {
        return NULL;
    }

    self = (modbus_rtu_slave_t)malloc(sizeof(struct modbus_rtu_slave));
    if (self == NULL)
    {
        return NULL;
    }
    if (modbus_rtu_slave_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t modbus_rtu_slave_stop(modbus_rtu_slave_t self)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    self->length = 0U;
    self->interval = 0U;
    (void)modbus_slave_root_stop(&self->slave);
    return 0;
}

error_t modbus_rtu_slave_delete(modbus_rtu_slave_t *self)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(*self != NULL, EINVAL);

    (void)modbus_rtu_slave_stop(*self);
    free(*self);
    *self = NULL;
    return 0;
}

uint32_t modbus_rtu_slave_buffer_size(modbus_rtu_slave_t self)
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

void *modbus_rtu_slave_buffer_addr(modbus_rtu_slave_t self)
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

error_t modbus_rtu_slave_on_step(modbus_rtu_slave_t self, uint32_t elapsed_us)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    if (self->interval == 0U)
    {
        return 0;
    }
    if (self->interval > elapsed_us)
    {
        self->interval -= elapsed_us;
        return 0;
    }

    self->interval = 0U;
    _modbus_rtu_slave_analysis(self);
    self->length = 0U;
    return 0;
}

error_t modbus_rtu_slave_on_recv(modbus_rtu_slave_t self, const void *data, uint32_t len)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT((data != NULL) || (len == 0U), EINVAL);

    if (len > (MODBUS_RTU_BUFFER_SIZE - self->length))
    {
        self->length = 0U;
        self->interval = 0U;
        return EINVAL;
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

error_t modbus_rtu_slave_add_node(modbus_rtu_slave_t self, modbus_slave_t node)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(node != NULL, EINVAL);

    if (node->id > 247U)
    {
        return EINVAL;
    }
    return modbus_slave_add_node(&self->slave, node);
}

modbus_slave_t modbus_rtu_slave_create_node(modbus_rtu_slave_t self,
                                            uint8_t id,
                                            modbus_exception_t (*on_read)(struct modbus_message *),
                                            modbus_exception_t (*on_write)(const struct modbus_message *))
{
    if (self == NULL)
    {
        return NULL;
    }
    if (id > 247U)
    {
        return NULL;
    }

    return modbus_slave_node_create(&self->slave, id, on_read, on_write);
}

error_t modbus_rtu_slave_remove_node(modbus_rtu_slave_t self, uint8_t id)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    if (id > 247U)
    {
        return EINVAL;
    }
    return modbus_slave_remove_node(&self->slave, id);
}

error_t modbus_rtu_slave_delete_node(modbus_rtu_slave_t self, uint8_t id)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    if (id > 247U)
    {
        return EINVAL;
    }
    return modbus_slave_delete_node(&self->slave, id);
}
