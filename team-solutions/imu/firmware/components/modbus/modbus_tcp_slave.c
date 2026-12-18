/// @file  modbus_tcp_slave.c
/// @brief Modbus TCP 从站（服务端）实现。
#include "modbus_tcp_slave.h"
#include "modbus.h"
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

/// @brief 构造 MBAP 头并发送一个响应。
/// @param self [in,out] 提供发送缓冲区与发送回调的从站。
/// @param transaction_id [in] 从请求中原样回显的事务标识符。
/// @param unit_id [in] 从请求中原样回显的单元标识符。
/// @param pdu_len [in] 已编码响应 PDU 的长度，单位字节。
static void _modbus_tcp_slave_send(modbus_tcp_slave_t self, uint16_t transaction_id,
                                   uint8_t unit_id, uint32_t pdu_len)
{
    struct modbus_tcp_mbap_wire *header;

    if ((MODBUS_TCP_MBAP_SIZE + pdu_len) > MODBUS_TCP_BUFFER_SIZE)
    {
        return;
    }

    header = &self->tx_buffer.mbap;
    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(transaction_id),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16((uint16_t)(1U + pdu_len)),
        .unit_id = unit_id,
    };
    self->config.on_send(self->tx_buffer.bytes,
                         MODBUS_TCP_MBAP_SIZE + pdu_len);
}

/// @brief 为给定的功能码发送异常响应。
/// @param self [in,out] 提供发送缓冲区与发送回调的从站。
/// @param transaction_id [in] 从请求中原样回显的事务标识符。
/// @param unit_id [in] 从请求中原样回显的单元标识符。
/// @param cmd [in] 原始请求的功能码。
/// @param exc [in] 写入响应 PDU 的 Modbus 异常码。
static void _modbus_tcp_slave_send_error(modbus_tcp_slave_t self, uint16_t transaction_id,
                                         uint8_t unit_id, uint8_t cmd, modbus_exception_t exc)
{
    uint8_t exception_cmd = cmd;
    union modbus_tcp_pdu_buffer *pdu =
        (union modbus_tcp_pdu_buffer *)(void *)
            &self->tx_buffer.bytes[MODBUS_TCP_MBAP_SIZE];
    struct modbus_tcp_exception_wire *response = &pdu->exception;

    U8_SET_FIELD(exception_cmd, 0U, 1U, 1U);
    *response = (struct modbus_tcp_exception_wire){
        .function = exception_cmd,
        .exception = (uint8_t)exc,
    };
    _modbus_tcp_slave_send(self, transaction_id, unit_id, sizeof(*response));
}

/// @brief 处理一个完整的 MBAP + PDU 请求帧。
/// @param self [in,out] 提供注册表、回调及发送缓冲区的从站。
/// @param frame [in] 完整请求，仅在本次调用期间被借用。
/// @param frame_len [in] 完整 ADU 的长度，单位字节。
static void _modbus_tcp_slave_process(
    modbus_tcp_slave_t self, const union modbus_tcp_buffer *frame,
    uint32_t frame_len)
{
    const struct modbus_tcp_mbap_wire *header = &frame->mbap;
    const union modbus_tcp_pdu_buffer *pdu =
        (const union modbus_tcp_pdu_buffer *)(const void *)
            &frame->bytes[MODBUS_TCP_MBAP_SIZE];
    union modbus_tcp_pdu_buffer *response_pdu =
        (union modbus_tcp_pdu_buffer *)(void *)
            &self->tx_buffer.bytes[MODBUS_TCP_MBAP_SIZE];
    uint16_t transaction_id;
    uint16_t pdu_length;
    uint8_t unit_id;
    uint8_t cmd;
    modbus_slave_t slave;

    if (frame_len < MODBUS_TCP_MBAP_SIZE)
    {
        return;
    }

    transaction_id = BE16_TO_CPU(header->transaction_id);
    pdu_length = BE16_TO_CPU(header->length);
    unit_id = header->unit_id;

    if (BE16_TO_CPU(header->protocol_id) != MODBUS_TCP_PROTOCOL_ID)
    {
        return;
    }
    if (pdu_length < 2U || pdu_length > (MODBUS_TCP_MAX_PDU_SIZE + 1U))
    {
        return;
    }
    if ((uint32_t)(MODBUS_TCP_MBAP_SIZE + pdu_length - 1U) != frame_len)
    {
        return;
    }

    cmd = pdu->function.function;

    slave = modbus_slave_find_node(&self->slave, unit_id);
    if (slave == NULL)
    {
        return;
    }

    self->message.id = unit_id;
    self->message.cmd = cmd;

    switch (cmd)
    {
    case MODBUS_READ_COIL:
    case MODBUS_READ_INPUT_COIL:
    {
        const struct modbus_tcp_read_request_wire *request;
        struct modbus_tcp_read_response_wire *response =
            &response_pdu->read_response;
        uint16_t len;
        uint16_t byte_cnt;

        if (pdu_length != 6U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }

        request = &pdu->read_request;
        self->message.addr = BE16_TO_CPU(request->address);
        len = BE16_TO_CPU(request->quantity);
        if (len == 0U || len > MODBUS_MAX_READ_COILS)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if ((uint32_t)self->message.addr + (uint32_t)len > 0x10000U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
            return;
        }

        byte_cnt = (uint16_t)((len + 7U) / 8U);
        if ((MODBUS_TCP_MBAP_SIZE + 2U + (uint32_t)byte_cnt) >
            MODBUS_TCP_BUFFER_SIZE)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (slave->on_read == NULL)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }

        *response = (struct modbus_tcp_read_response_wire){
            .function = cmd,
            .byte_count = (uint8_t)byte_cnt,
        };
        for (uint32_t i = 0; i < byte_cnt; i++)
        {
            response->data[i] = 0U;
        }
        self->message.request_addr = self->message.addr;
        self->message.request_len = len;
        for (uint16_t i = 0; i < len; i++)
        {
            modbus_exception_t err = slave->on_read(&self->message);
            if (err != 0)
            {
                _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                             err);
                return;
            }
            if (self->message.data != 0U)
            {
                MODBUS_COIL_SET(response->data, i, 1U);
            }
            self->message.addr++;
        }
        _modbus_tcp_slave_send(self, transaction_id, unit_id, 2U + byte_cnt);
        return;
    }

    case MODBUS_READ_REGS:
    case MODBUS_READ_INPUT_REGS:
    {
        const struct modbus_tcp_read_request_wire *request;
        struct modbus_tcp_read_registers_response_wire *response =
            &response_pdu->read_registers_response;
        uint16_t len;
        uint8_t byte_cnt;

        if (pdu_length != 6U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }

        request = &pdu->read_request;
        self->message.addr = BE16_TO_CPU(request->address);
        len = BE16_TO_CPU(request->quantity);
        if (len == 0U || len > MODBUS_MAX_READ_REGS)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if ((uint32_t)self->message.addr + (uint32_t)len > 0x10000U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
            return;
        }
        if ((MODBUS_TCP_MBAP_SIZE + 2U + ((uint32_t)len * 2U)) >
            MODBUS_TCP_BUFFER_SIZE)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (slave->on_read == NULL)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }

        byte_cnt = (uint8_t)(len * 2U);
        *response = (struct modbus_tcp_read_registers_response_wire){
            .function = cmd,
            .byte_count = byte_cnt,
        };
        self->message.request_addr = self->message.addr;
        self->message.request_len = len;
        for (uint16_t i = 0; i < len; i++)
        {
            modbus_exception_t err = slave->on_read(&self->message);
            if (err != 0)
            {
                _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                             err);
                return;
            }
            response->data[i] = CPU_TO_BE16(self->message.data);
            self->message.addr++;
        }
        _modbus_tcp_slave_send(self, transaction_id, unit_id, 2U + byte_cnt);
        return;
    }

    case MODBUS_WRITE_SINGLE_COIL:
    {
        const struct modbus_tcp_write_single_wire *request;
        struct modbus_tcp_write_single_wire *response =
            &response_pdu->write_single;
        uint16_t coil_value;
        modbus_exception_t err;

        if (pdu_length != 6U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }

        request = &pdu->write_single;
        self->message.addr = BE16_TO_CPU(request->address);
        coil_value = BE16_TO_CPU(request->value);
        if (coil_value != 0xFF00U && coil_value != 0x0000U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (slave->on_write == NULL)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }
        self->message.data = (coil_value == 0xFF00U) ? 1U : 0U;
        self->message.request_addr = self->message.addr;
        self->message.request_len = 1U;
        err = slave->on_write(&self->message);
        if (err != 0)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         err);
            return;
        }
        *response = *request;
        _modbus_tcp_slave_send(self, transaction_id, unit_id,
                               sizeof(*response));
        return;
    }

    case MODBUS_WRITE_SINGLE_REG:
    {
        const struct modbus_tcp_write_single_wire *request;
        struct modbus_tcp_write_single_wire *response =
            &response_pdu->write_single;
        modbus_exception_t err;

        if (pdu_length != 6U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }

        request = &pdu->write_single;
        self->message.addr = BE16_TO_CPU(request->address);
        self->message.data = BE16_TO_CPU(request->value);
        self->message.request_addr = self->message.addr;
        self->message.request_len = 1U;
        if (slave->on_write == NULL)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }
        err = slave->on_write(&self->message);
        if (err != 0)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         err);
            return;
        }
        *response = *request;
        _modbus_tcp_slave_send(self, transaction_id, unit_id,
                               sizeof(*response));
        return;
    }

    case MODBUS_WRITE_MUL_COILS:
    {
        const struct modbus_tcp_write_multiple_wire *request;
        struct modbus_tcp_write_response_wire *response =
            &response_pdu->write_response;
        uint16_t len;
        uint8_t byte_cnt;
        modbus_exception_t err;

        if (pdu_length < 7U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }

        request = &pdu->write_multiple;
        self->message.addr = BE16_TO_CPU(request->address);
        len = BE16_TO_CPU(request->quantity);
        byte_cnt = request->byte_count;
        if (len == 0U || len > MODBUS_MAX_WRITE_COILS)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if ((uint32_t)self->message.addr + (uint32_t)len > 0x10000U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
            return;
        }
        if (byte_cnt != (uint8_t)((len + 7U) / 8U))
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (pdu_length != (uint16_t)(7U + byte_cnt))
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (!modbus_coil_padding_is_zero(request->data, len))
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (slave->on_write == NULL)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }
        self->message.request_addr = self->message.addr;
        self->message.request_len = len;
        for (uint16_t i = 0U; i < len; i++)
        {
            self->message.data = MODBUS_COIL_GET(request->data, i);
            err = slave->on_write(&self->message);
            if (err != 0)
            {
                _modbus_tcp_slave_send_error(
                    self, transaction_id, unit_id, cmd,
                    err);
                return;
            }
            self->message.addr++;
        }
        *response = (struct modbus_tcp_write_response_wire){
            .function = cmd,
            .address = request->address,
            .quantity = request->quantity,
        };
        _modbus_tcp_slave_send(self, transaction_id, unit_id,
                               sizeof(*response));
        return;
    }

    case MODBUS_WRITE_MUL_REGS:
    {
        const struct modbus_tcp_write_multiple_registers_wire *request;
        struct modbus_tcp_write_response_wire *response =
            &response_pdu->write_response;
        uint16_t len;
        uint8_t byte_cnt;
        modbus_exception_t err;

        if (pdu_length < 7U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }

        request = &pdu->write_multiple_registers;
        self->message.addr = BE16_TO_CPU(request->address);
        len = BE16_TO_CPU(request->quantity);
        byte_cnt = request->byte_count;
        if (len == 0U || len > MODBUS_MAX_WRITE_REGS)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if ((uint32_t)self->message.addr + (uint32_t)len > 0x10000U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
            return;
        }
        if (byte_cnt != (uint8_t)(len * 2U))
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (pdu_length != (uint16_t)(7U + byte_cnt))
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (slave->on_write == NULL)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }
        self->message.request_addr = self->message.addr;
        self->message.request_len = len;
        for (uint16_t i = 0U; i < len; i++)
        {
            self->message.data = BE16_TO_CPU(request->data[i]);
            err = slave->on_write(&self->message);
            if (err != 0)
            {
                _modbus_tcp_slave_send_error(
                    self, transaction_id, unit_id, cmd,
                    err);
                return;
            }
            self->message.addr++;
        }
        *response = (struct modbus_tcp_write_response_wire){
            .function = cmd,
            .address = request->address,
            .quantity = request->quantity,
        };
        _modbus_tcp_slave_send(self, transaction_id, unit_id,
                               sizeof(*response));
        return;
    }

    case MODBUS_READ_WRITE_REGS:
    {
        const struct modbus_tcp_read_write_wire *request;
        struct modbus_tcp_read_registers_response_wire *response =
            &response_pdu->read_registers_response;
        uint16_t read_addr;
        uint16_t write_addr;
        uint16_t read_len, write_len;
        uint8_t write_cnt;
        modbus_exception_t err;

        if (pdu_length < 11U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }

        request = &pdu->read_write;
        read_addr = BE16_TO_CPU(request->read_address);
        read_len = BE16_TO_CPU(request->read_quantity);
        write_addr = BE16_TO_CPU(request->write_address);
        write_len = BE16_TO_CPU(request->write_quantity);
        write_cnt = request->byte_count;

        if (read_len == 0U || read_len > MODBUS_MAX_RW_READ_REGS ||
            write_len == 0U || write_len > MODBUS_MAX_RW_WRITE_REGS)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if ((uint32_t)read_addr + (uint32_t)read_len > 0x10000U ||
            (uint32_t)write_addr + (uint32_t)write_len > 0x10000U)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
            return;
        }
        if (write_cnt != (uint8_t)(write_len * 2U))
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if (pdu_length != (uint16_t)(11U + write_cnt))
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if ((MODBUS_TCP_MBAP_SIZE + 2U +
             ((uint32_t)read_len * 2U)) > MODBUS_TCP_BUFFER_SIZE)
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
            return;
        }
        if ((slave->on_read == NULL) || (slave->on_write == NULL))
        {
            _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                         MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
            return;
        }

        self->message.cmd = MODBUS_READ_WRITE_REGS;
        self->message.addr = write_addr;
        self->message.request_addr = write_addr;
        self->message.request_len = write_len;
        for (uint16_t i = 0U; i < write_len; i++)
        {
            self->message.data = BE16_TO_CPU(request->data[i]);
            err = slave->on_write(&self->message);
            if (err != 0)
            {
                _modbus_tcp_slave_send_error(
                    self, transaction_id, unit_id, cmd,
                    err);
                return;
            }
            self->message.addr++;
        }

        *response = (struct modbus_tcp_read_registers_response_wire){
            .function = cmd,
            .byte_count = (uint8_t)(read_len * 2U),
        };
        self->message.addr = read_addr;
        self->message.request_addr = read_addr;
        self->message.request_len = read_len;
        for (uint16_t i = 0U; i < read_len; i++)
        {
            err = slave->on_read(&self->message);
            if (err != 0)
            {
                _modbus_tcp_slave_send_error(
                    self, transaction_id, unit_id, cmd,
                    err);
                return;
            }
            response->data[i] = CPU_TO_BE16(self->message.data);
            self->message.addr++;
        }
        _modbus_tcp_slave_send(self, transaction_id, unit_id,
                               2U + ((uint32_t)read_len * 2U));
        return;
    }

    default:
        _modbus_tcp_slave_send_error(self, transaction_id, unit_id, cmd,
                                     MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
        return;
    }
}

/// @brief 从 RX 缓冲区解析出一个完整的 MBAP + PDU 帧。
/// @param self [in,out] 其累积流缓冲区被检查的从站。
/// @return 已消耗的字节数；缓冲区中的帧不完整时返回 0。
static uint32_t _modbus_tcp_slave_try_parse(modbus_tcp_slave_t self)
{
    const struct modbus_tcp_mbap_wire *header;
    uint16_t pdu_length;
    uint32_t total_len;

    if (self->rx_length < MODBUS_TCP_MBAP_SIZE)
    {
        return 0;
    }

    header = &self->rx_buffer.mbap;
    pdu_length = BE16_TO_CPU(header->length);
    total_len = (uint32_t)(MODBUS_TCP_MBAP_SIZE + pdu_length - 1U);
    if (self->rx_length < total_len)
    {
        return 0;
    }

    _modbus_tcp_slave_process(self, &self->rx_buffer, total_len);
    return total_len;
}

error_t modbus_tcp_slave_init(modbus_tcp_slave_t self,
                              const struct modbus_tcp_slave_config *config)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(config != NULL, EINVAL);

    if ((config->on_send == NULL) || (config->on_disconnect == NULL))
    {
        return EINVAL;
    }

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;
    (void)modbus_slave_root_init(&self->slave, NULL, NULL);
    return 0;
}

modbus_tcp_slave_t modbus_tcp_slave_create(
    const struct modbus_tcp_slave_config *config)
{
    modbus_tcp_slave_t self;

    if (config == NULL)
    {
        return NULL;
    }
    self = (modbus_tcp_slave_t)malloc(sizeof(struct modbus_tcp_slave));
    if (self == NULL)
    {
        return NULL;
    }
    if (modbus_tcp_slave_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t modbus_tcp_slave_stop(modbus_tcp_slave_t self)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    self->rx_length = 0U;
    (void)modbus_slave_root_stop(&self->slave);
    self->stopped = true;
    return 0;
}

error_t modbus_tcp_slave_delete(modbus_tcp_slave_t *self)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(*self != NULL, EINVAL);

    (void)modbus_tcp_slave_stop(*self);
    free(*self);
    *self = NULL;
    return 0;
}

/// @brief 停止从站并通知一次致命的流错误。
/// @param self [in,out] 失去流同步的从站。
/// @param error [in] 致命的 `EINVAL` 或 `EMSGSIZE` 结果。
/// @return 同步通知完成后返回传入的致命错误。
static error_t _modbus_tcp_slave_fatal_stop(modbus_tcp_slave_t self,
                                            error_t error)
{
    (void)modbus_tcp_slave_stop(self);
    self->config.on_disconnect(self, error);
    return error;
}

error_t modbus_tcp_slave_on_recv(modbus_tcp_slave_t self, const void *data, uint32_t len)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT((data != NULL) || (len == 0U), EINVAL);

    const uint8_t *p = (const uint8_t *)data;
    uint32_t remaining = len;

    if (self->stopped)
    {
        return ENODEV;
    }
    while (remaining > 0U)
    {
        uint32_t copy_len;
        uint32_t consumed;

        if (self->rx_length >= MODBUS_TCP_BUFFER_SIZE)
        {
            return _modbus_tcp_slave_fatal_stop(self, EMSGSIZE);
        }

        copy_len = remaining;
        if (copy_len > (MODBUS_TCP_BUFFER_SIZE - self->rx_length))
        {
            copy_len = MODBUS_TCP_BUFFER_SIZE - self->rx_length;
        }

        if (p != &self->rx_buffer.bytes[self->rx_length])
        {
            (void)memcpy(&self->rx_buffer.bytes[self->rx_length], p, copy_len);
        }
        self->rx_length += copy_len;
        p += copy_len;
        remaining -= copy_len;

        /* 解析缓冲区中所有完整的帧。 */
        while (self->rx_length >= MODBUS_TCP_MBAP_SIZE)
        {
            const struct modbus_tcp_mbap_wire *header =
                &self->rx_buffer.mbap;
            const uint16_t protocol_id = BE16_TO_CPU(header->protocol_id);
            const uint16_t pdu_length = BE16_TO_CPU(header->length);
            uint32_t total_len;

            if (protocol_id != MODBUS_TCP_PROTOCOL_ID)
            {
                return _modbus_tcp_slave_fatal_stop(self, EINVAL);
            }
            if ((pdu_length < 2U) ||
                (pdu_length > (MODBUS_TCP_MAX_PDU_SIZE + 1U)))
            {
                return _modbus_tcp_slave_fatal_stop(self, EINVAL);
            }
            total_len =
                (uint32_t)(MODBUS_TCP_MBAP_SIZE + pdu_length - 1U);
            if (total_len > MODBUS_TCP_BUFFER_SIZE)
            {
                return _modbus_tcp_slave_fatal_stop(self, EMSGSIZE);
            }
            consumed = _modbus_tcp_slave_try_parse(self);
            if (consumed == 0U)
            {
                break;
            }
            if (consumed >= self->rx_length)
            {
                self->rx_length = 0;
                continue;
            }
            self->rx_length -= consumed;
            (void)memmove(self->rx_buffer.bytes,
                          &self->rx_buffer.bytes[consumed], self->rx_length);
        }
    }

    return 0;
}

error_t modbus_tcp_slave_add_node(modbus_tcp_slave_t self, modbus_slave_t node)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(node != NULL, EINVAL);

    if (self->stopped)
    {
        return ENODEV;
    }
    return modbus_slave_add_node(&self->slave, node);
}

modbus_slave_t modbus_tcp_slave_create_node(modbus_tcp_slave_t self,
                                            uint8_t id,
                                            modbus_exception_t (*on_read)(struct modbus_message *),
                                            modbus_exception_t (*on_write)(const struct modbus_message *))
{
    if (self == NULL)
    {
        return NULL;
    }
    if (self->stopped)
    {
        return NULL;
    }

    return modbus_slave_node_create(&self->slave, id, on_read, on_write);
}

error_t modbus_tcp_slave_remove_node(modbus_tcp_slave_t self, uint8_t id)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    if (self->stopped)
    {
        return ENODEV;
    }
    return modbus_slave_remove_node(&self->slave, id);
}

error_t modbus_tcp_slave_delete_node(modbus_tcp_slave_t self, uint8_t id)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    if (self->stopped)
    {
        return ENODEV;
    }
    return modbus_slave_delete_node(&self->slave, id);
}
