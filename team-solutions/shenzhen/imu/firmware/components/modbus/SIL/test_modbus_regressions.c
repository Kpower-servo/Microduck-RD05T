/// @file  test_modbus_regressions.c
/// @brief Modbus 归属、流、边界、广播与填充测试。

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compat.h"
#include "base.h"
#include "modbus.h"
#include "modbus_rtu.h"
#include "modbus_tcp.h"
#include "modbus_tcp_master.h"
#include "modbus_tcp_slave.h"

#define ASSERT(cond, msg)                                                     \
    do                                                                        \
    {                                                                         \
        if (!(cond))                                                          \
        {                                                                     \
            printf("  FAIL: %s (line %d)\n", (msg), __LINE__);             \
            return false;                                                     \
        }                                                                     \
    } while (0)
#define PASS(name) printf("  PASS: %s\n", (name))

typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

#define TEST_WIRE_BUFFER_SIZE                                                 \
    ((MODBUS_RTU_BUFFER_SIZE > MODBUS_TCP_BUFFER_SIZE)                            \
         ? MODBUS_RTU_BUFFER_SIZE                                                 \
         : MODBUS_TCP_BUFFER_SIZE)

static uint8_t g_tx[TEST_WIRE_BUFFER_SIZE];
static uint32_t g_tx_len;
static uint32_t g_tx_count;
static uint32_t g_read_count;
static uint32_t g_write_count;
static uint16_t g_last_write;
static uint16_t g_last_addr;
static modbus_cmd_t g_last_read_command;
static modbus_cmd_t g_last_write_command;
static uint32_t g_completion_count;
static error_t g_completion_error;
static bool g_completion_had_active_request;
static uint32_t g_disconnect_count;
static error_t g_disconnect_error;
static bool g_stopped_in_disconnect;
static uint32_t g_rx_length_in_disconnect;
static modbus_rtu_master_t g_broadcast_master;
static error_t g_broadcast_receive_result;
static uint32_t g_broadcast_send_length;

/// @brief 在一次协议操作之前复位回调观测结果。
static void _reset_observations(void)
{
    g_tx_len = 0U;
    g_tx_count = 0U;
    g_read_count = 0U;
    g_write_count = 0U;
    g_last_write = 0U;
    g_last_addr = 0U;
    g_last_read_command = MODBUS_NONE_COMM;
    g_last_write_command = MODBUS_NONE_COMM;
    g_completion_count = 0U;
    g_completion_error = ENODEV;
    g_completion_had_active_request = true;
    g_disconnect_count = 0U;
    g_disconnect_error = 0;
    g_stopped_in_disconnect = false;
    g_rx_length_in_disconnect = UINT32_MAX;
    g_broadcast_send_length = 0U;
    (void)memset(g_tx, 0, sizeof(g_tx));
}

/// @brief 捕获一次同步的 RTU 或 TCP 发送。
/// @param data [in] 调用期内的帧字节。
/// @param len [in] 帧长度，单位字节。
static void _on_send(const void *data, uint32_t len)
{
    g_tx_count++;
    g_tx_len = len;
    if (len <= sizeof(g_tx))
    {
        (void)memcpy(g_tx, data, len);
    }
}

/// @brief 在 RTU 广播发送期间回灌任意响应字节。
/// @param data [in] 调用期内的广播请求字节。
/// @param len [in] 广播请求长度，单位字节。
static void _on_broadcast_send(const void *data, uint32_t len)
{
    const uint8_t response_byte = 0xA5U;

    g_broadcast_send_length = len;
    _on_send(data, len);
    g_broadcast_receive_result = modbus_rtu_master_on_recv(
        g_broadcast_master, &response_byte, sizeof(response_byte));
}

/// @brief 提供确定性的寄存器或线圈值。
/// @param message [in,out] 接收数值的调用期读消息。
/// @return 记录该次读操作后返回 0。
static modbus_exception_t _on_read(struct modbus_message *message)
{
    g_read_count++;
    g_last_read_command = message->cmd;
    message->data = (uint16_t)(message->addr + 1U);
    return 0;
}

/// @brief 记录一次确定性的写回调。
/// @param message [in] 调用期写消息。
/// @return 记录该次写操作后返回 0。
static modbus_exception_t _on_write(const struct modbus_message *message)
{
    g_write_count++;
    g_last_addr = message->addr;
    g_last_write = message->data;
    g_last_write_command = message->cmd;
    return 0;
}

/// @brief 记录一次 RTU 主站完成。
/// @param self [in] 其请求已完成的主站。
/// @param error [in] 终态事务结果。
static void _on_rtu_completion(modbus_rtu_master_t self, error_t error)
{
    g_completion_count++;
    g_completion_error = error;
    g_completion_had_active_request = self->has_execute;
    g_tx_len = self->length;
}

/// @brief 记录一次 TCP 主站完成。
/// @param self [in] 其请求已完成的主站。
/// @param error [in] 终态事务结果。
static void _on_tcp_completion(modbus_tcp_master_t self, error_t error)
{
    g_completion_count++;
    g_completion_error = error;
    g_completion_had_active_request = self->has_execute;
    g_tx_len = self->rx_length;
}

/// @brief 记录一次 TCP 主站的致命停止通知。
/// @param self [in] 已置于停止状态的主站。
/// @param error [in] 致命的流错误。
static void _on_master_disconnect(modbus_tcp_master_t self, error_t error)
{
    g_disconnect_count++;
    g_disconnect_error = error;
    g_stopped_in_disconnect = self->stopped;
    g_rx_length_in_disconnect = self->rx_length;
}

/// @brief 记录一次 TCP 从站的致命停止通知。
/// @param self [in] 已置于停止状态的从站。
/// @param error [in] 致命的流错误。
static void _on_slave_disconnect(modbus_tcp_slave_t self, error_t error)
{
    g_disconnect_count++;
    g_disconnect_error = error;
    g_stopped_in_disconnect = self->stopped;
    g_rx_length_in_disconnect = self->rx_length;
}

/// @brief 以给定的 PDU 为内容构建一个 Modbus TCP ADU。
/// @param adu [out] 足以容纳完整 ADU 的存储空间。
/// @param transaction_id [in] 事务标识符。
/// @param unit_id [in] 单元标识符。
/// @param pdu [in] 本次调用借用的 PDU 字节。
/// @param pdu_length [in] PDU 长度，单位字节。
/// @return 完整 ADU 的长度，单位字节。
static uint32_t _build_tcp_adu(uint8_t *adu, uint16_t transaction_id,
                               uint8_t unit_id, const uint8_t *pdu,
                               uint16_t pdu_length)
{
    struct modbus_tcp_mbap_wire *header =
        (struct modbus_tcp_mbap_wire *)(void *)adu;

    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(transaction_id),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16((uint16_t)(1U + pdu_length)),
        .unit_id = unit_id,
    };

    if (pdu != &adu[MODBUS_TCP_MBAP_SIZE])
    {
        (void)memcpy(&adu[MODBUS_TCP_MBAP_SIZE], pdu, pdu_length);
    }
    return MODBUS_TCP_MBAP_SIZE + pdu_length;
}

/// @brief 构建一个用于标量回调的 FC17 RTU 请求。
/// @param frame [out] 足以容纳完整请求的存储空间。
/// @param read_quantity [in] 请求读取的寄存器数量。
/// @param write_quantity [in] 提供的待写寄存器数量。
/// @return 完整 RTU 请求的长度，单位字节。
static uint32_t _build_rtu_fc17(uint8_t *frame, uint16_t read_quantity,
                                uint16_t write_quantity)
{
    const uint16_t byte_count = (uint16_t)(write_quantity * 2U);
    struct modbus_rtu_read_write_wire *request =
        (struct modbus_rtu_read_write_wire *)(void *)frame;
    struct modbus_rtu_crc_wire *crc;

    (void)memset(frame, 0, 13U + byte_count);
    *request = (struct modbus_rtu_read_write_wire){
        .id = 1U,
        .cmd = MODBUS_READ_WRITE_REGS,
        .read_addr = CPU_TO_BE16(0U),
        .read_len = CPU_TO_BE16(read_quantity),
        .write_addr = CPU_TO_BE16(0U),
        .write_len = CPU_TO_BE16(write_quantity),
        .cnt = (uint8_t)byte_count,
    };
    for (uint16_t index = 0U; index < write_quantity; index++)
    {
        request->data[index] =
            CPU_TO_BE16((uint16_t)(0x1000U + index));
    }
    crc = (struct modbus_rtu_crc_wire *)(void *)&frame[11U + byte_count];
    crc->crc = CPU_TO_LE16(
        modbus_crc(frame, (uint16_t)(11U + byte_count)));
    return 13U + byte_count;
}

/// @brief 构建一个用于标量回调的 FC17 TCP 请求。
/// @param frame [out] 足以容纳完整请求的存储空间。
/// @param read_quantity [in] 请求读取的寄存器数量。
/// @param write_quantity [in] 提供的待写寄存器数量。
/// @return 完整 TCP 请求的长度，单位字节。
static uint32_t _build_tcp_fc17(uint8_t *frame, uint16_t read_quantity,
                                uint16_t write_quantity)
{
    const uint16_t byte_count = (uint16_t)(write_quantity * 2U);
    const uint16_t pdu_length = (uint16_t)(10U + byte_count);
    struct modbus_tcp_mbap_wire *header =
        (struct modbus_tcp_mbap_wire *)(void *)frame;
    struct modbus_tcp_read_write_wire *request =
        (struct modbus_tcp_read_write_wire *)(void *)
            &frame[MODBUS_TCP_MBAP_SIZE];

    (void)memset(frame, 0, MODBUS_TCP_MBAP_SIZE + pdu_length);
    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(1U),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16((uint16_t)(1U + pdu_length)),
        .unit_id = 1U,
    };
    *request = (struct modbus_tcp_read_write_wire){
        .function = MODBUS_READ_WRITE_REGS,
        .read_address = CPU_TO_BE16(0U),
        .read_quantity = CPU_TO_BE16(read_quantity),
        .write_address = CPU_TO_BE16(0U),
        .write_quantity = CPU_TO_BE16(write_quantity),
        .byte_count = (uint8_t)byte_count,
    };
    for (uint16_t index = 0U; index < write_quantity; index++)
    {
        request->data[index] =
            CPU_TO_BE16((uint16_t)(0x1000U + index));
    }
    return MODBUS_TCP_MBAP_SIZE + pdu_length;
}

/// @brief 构建一个用于标量回调的 FC0F 或 FC10 RTU 请求。
/// @param frame [out] 足以容纳完整请求的存储空间。
/// @param command [in] 多线圈或多寄存器功能码。
/// @param quantity [in] 线圈或寄存器的数量。
/// @return 完整 RTU 请求的长度，单位字节。
static uint32_t _build_rtu_multi_write(uint8_t *frame, modbus_cmd_t command,
                                       uint16_t quantity)
{
    const uint16_t byte_count = (command == MODBUS_WRITE_MUL_COILS)
                                    ? (uint16_t)((quantity + 7U) / 8U)
                                     : (uint16_t)(quantity * 2U);
    struct modbus_rtu_write_multiple_coils_wire *coil_request =
        (struct modbus_rtu_write_multiple_coils_wire *)(void *)frame;
    struct modbus_rtu_write_multiple_registers_wire *register_request =
        (struct modbus_rtu_write_multiple_registers_wire *)(void *)frame;
    struct modbus_rtu_crc_wire *crc;

    (void)memset(frame, 0, 9U + byte_count);
    coil_request->id = 1U;
    coil_request->cmd = (uint8_t)command;
    coil_request->addr = CPU_TO_BE16(0U);
    coil_request->len = CPU_TO_BE16(quantity);
    coil_request->cnt = (uint8_t)byte_count;
    for (uint16_t index = 0U; index < quantity; index++)
    {
        if (command == MODBUS_WRITE_MUL_COILS)
        {
            U8_SET_FIELD(coil_request->data[index / 8U],
                         7U - (index % 8U), 1U, (index + 1U) % 2U);
            continue;
        }
        register_request->data[index] =
            CPU_TO_BE16((uint16_t)(0x2000U + index));
    }
    crc = (struct modbus_rtu_crc_wire *)(void *)&frame[7U + byte_count];
    crc->crc = CPU_TO_LE16(
        modbus_crc(frame, (uint16_t)(7U + byte_count)));
    return 9U + byte_count;
}

/// @brief 构建一个用于标量回调的 FC0F 或 FC10 TCP 请求。
/// @param frame [out] 足以容纳完整请求的存储空间。
/// @param command [in] 多线圈或多寄存器功能码。
/// @param quantity [in] 线圈或寄存器的数量。
/// @return 完整 TCP 请求的长度，单位字节。
static uint32_t _build_tcp_multi_write(uint8_t *frame, modbus_cmd_t command,
                                       uint16_t quantity)
{
    const uint16_t byte_count = (command == MODBUS_WRITE_MUL_COILS)
                                    ? (uint16_t)((quantity + 7U) / 8U)
                                    : (uint16_t)(quantity * 2U);
    const uint16_t pdu_length = (uint16_t)(6U + byte_count);
    struct modbus_tcp_mbap_wire *header =
        (struct modbus_tcp_mbap_wire *)(void *)frame;
    struct modbus_tcp_write_multiple_wire *coil_request =
        (struct modbus_tcp_write_multiple_wire *)(void *)
            &frame[MODBUS_TCP_MBAP_SIZE];
    struct modbus_tcp_write_multiple_registers_wire *register_request =
        (struct modbus_tcp_write_multiple_registers_wire *)(void *)
            &frame[MODBUS_TCP_MBAP_SIZE];

    (void)memset(frame, 0, MODBUS_TCP_MBAP_SIZE + pdu_length);
    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(1U),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16((uint16_t)(1U + pdu_length)),
        .unit_id = 1U,
    };
    coil_request->function = (uint8_t)command;
    coil_request->address = CPU_TO_BE16(0U);
    coil_request->quantity = CPU_TO_BE16(quantity);
    coil_request->byte_count = (uint8_t)byte_count;
    for (uint16_t index = 0U; index < quantity; index++)
    {
        if (command == MODBUS_WRITE_MUL_COILS)
        {
            U8_SET_FIELD(coil_request->data[index / 8U],
                         7U - (index % 8U), 1U, (index + 1U) % 2U);
            continue;
        }
        register_request->data[index] =
            CPU_TO_BE16((uint16_t)(0x2000U + index));
    }
    return MODBUS_TCP_MBAP_SIZE + pdu_length;
}

/// @brief 以一个节拍的间隔处理一个完整的 RTU 请求。
/// @param slave [in,out] 接收请求的从站。
/// @param frame [in] 本次调用借用的完整请求。
/// @param length [in] 请求长度，单位字节。
/// @return 成功返回 0，否则返回接收/步进错误。
static error_t _process_rtu_request(modbus_rtu_slave_t slave,
                                    const uint8_t *frame, uint32_t length)
{
    error_t result = modbus_rtu_slave_on_recv(slave, frame, length);

    if (result != 0)
    {
        return result;
    }
    return modbus_rtu_slave_on_step(slave, 1U);
}

/// @brief 构建一个带有指定填充模式的打包线圈字节。
/// @param used_bits [in] 承载线圈的协议低位数量。
/// @param padding_pattern [in] 拷贝到未使用高位中的模式。
/// @return 按本仓库位序约定打包的线圈字节。
static uint8_t _coil_byte(uint8_t used_bits, uint8_t padding_pattern)
{
    uint8_t value = 0U;

    for (uint32_t bit = 0U; bit < used_bits; bit++)
    {
        U8_SET_FIELD(value, 7U - bit, 1U, (bit % 2U) == 0U ? 1U : 0U);
    }
    for (uint32_t bit = used_bits; bit < 8U; bit++)
    {
        const uint32_t pattern_bit = bit - used_bits;
        const uint8_t set = U8_GET_FIELD(
            padding_pattern, 7U - pattern_bit, 1U);

        U8_SET_FIELD(value, 7U - bit, 1U, set);
    }
    return value;
}

/// @brief 校验外部配置可以重新初始化每一个传输对象。
/// @return 当重新初始化清除了此前全部运行时状态时返回 true。
static bool test_transport_reinitialization(void)
{
    struct
    {
        struct
        {
            struct modbus_rtu_master object;
        } rtu_master;
        struct
        {
            struct modbus_rtu_slave object;
        } rtu_slave;
        struct
        {
            struct modbus_tcp_master object;
        } tcp_master;
        struct
        {
            struct modbus_tcp_slave object;
        } tcp_slave;
        struct
        {
            uint16_t rtu_value;
            uint16_t tcp_value;
            uint8_t rtu_request[8];
            uint8_t tcp_request[MODBUS_TCP_MBAP_SIZE + 5U];
            uint8_t zeros[TEST_WIRE_BUFFER_SIZE];
        } wire;
    } fixture = {0};
    const struct modbus_rtu_master_config rtu_master_first = {
        .interval = 3U,
        .on_send = _on_send,
        .on_completion = NULL,
    };
    const struct modbus_rtu_master_config rtu_master_second = {
        .interval = 4U,
        .on_send = _on_send,
        .on_completion = _on_rtu_completion,
    };
    const struct modbus_rtu_slave_config rtu_slave_first = {
        .interval = 3U,
        .on_send = _on_send,

    };
    const struct modbus_rtu_slave_config rtu_slave_second = {
        .interval = 1U,
        .on_send = _on_send,
        .on_read = _on_read,
        .on_write = _on_write,
    };
    const struct modbus_tcp_master_config tcp_master_first = {
        .interval = 2U,
        .on_send = _on_send,
        .on_completion = NULL,
        .on_disconnect = _on_master_disconnect,
    };
    const struct modbus_tcp_master_config tcp_master_second = {
        .interval = 6U,
        .on_send = _on_send,
        .on_completion = _on_tcp_completion,
        .on_disconnect = _on_master_disconnect,
    };
    const struct modbus_tcp_slave_config tcp_slave_first = {
        .on_send = _on_send,
        .on_disconnect = _on_slave_disconnect,
    };
    const struct modbus_tcp_slave_config tcp_slave_second = {
        .on_send = _on_send,
        .on_disconnect = _on_slave_disconnect,
    };
    struct modbus_execute execute = {
        .id = 0U,
        .cmd = MODBUS_WRITE_SINGLE_REG,
        .timeout = 20U,
        .addr = 2U,
        .len = 1U,
        .data = &fixture.wire.rtu_value,
        .read_addr = 0U,
        .read_len = 0U,
        .read_data = NULL,
        .write_addr = 0U,
        .write_len = 0U,
        .write_data = NULL,
    };
    const uint8_t tcp_write_pdu[5] = {
        MODBUS_WRITE_SINGLE_REG, 0U, 2U, 0x12U, 0x34U};

    fixture.wire.rtu_value = 0x1234U;
    fixture.wire.tcp_value = 0x5678U;
    (void)memset(&fixture.rtu_master.object, 0xA5,
                 sizeof(fixture.rtu_master.object));
    ASSERT(modbus_rtu_master_init(&fixture.rtu_master.object,
                                  &rtu_master_first) == 0,
           "initialize arbitrary RTU master storage");
    execute.id = 1U;
    ASSERT(modbus_rtu_master_execution(&fixture.rtu_master.object,
                                       &execute) == 0 &&
               fixture.rtu_master.object.has_execute,
           "create RTU master runtime state before reinitialization");
    ASSERT(modbus_rtu_master_init(&fixture.rtu_master.object,
                                  &rtu_master_second) == 0,
           "reinitialize RTU master from an external config");
    ASSERT(fixture.rtu_master.object.config.interval == 4U &&
               fixture.rtu_master.object.config.on_completion ==
                   _on_rtu_completion &&
               !fixture.rtu_master.object.has_execute &&
               fixture.rtu_master.object.length == 0U &&
               fixture.rtu_master.object.timeout == 0U &&
               fixture.rtu_master.object.interval == 0U &&
               memcmp(fixture.rtu_master.object.buffer.bytes,
                      fixture.wire.zeros,
                      sizeof(fixture.rtu_master.object.buffer)) == 0,
           "RTU master reinitialization establishes a fresh state");
    execute.id = 0U;
    _reset_observations();
    ASSERT(modbus_rtu_master_execution(&fixture.rtu_master.object,
                                       &execute) == 0 &&
               g_tx_count == 1U && g_completion_count == 1U &&
               g_completion_error == 0,
           "reinitialized RTU master remains usable");

    (void)memset(&fixture.rtu_slave.object, 0xA5,
                 sizeof(fixture.rtu_slave.object));
    ASSERT(modbus_rtu_slave_init(&fixture.rtu_slave.object,
                                 &rtu_slave_first) == 0,
           "initialize arbitrary RTU slave storage");
    ASSERT(modbus_rtu_slave_on_recv(&fixture.rtu_slave.object,
                                    fixture.wire.rtu_request, 1U) == 0 &&
               fixture.rtu_slave.object.length == 1U,
           "create RTU slave runtime state before reinitialization");
    ASSERT(modbus_rtu_slave_init(&fixture.rtu_slave.object,
                                 &rtu_slave_second) == 0,
           "reinitialize RTU slave from an external config");
    ASSERT(fixture.rtu_slave.object.config.interval == 1U &&
               fixture.rtu_slave.object.config.on_write == _on_write &&
               fixture.rtu_slave.object.length == 0U &&
               fixture.rtu_slave.object.interval == 0U &&
               fixture.rtu_slave.object.slave.slave.owner ==
                   &fixture.rtu_slave.object.slave &&
               memcmp(fixture.rtu_slave.object.buffer.bytes,
                      fixture.wire.zeros,
                      sizeof(fixture.rtu_slave.object.buffer)) == 0,
           "RTU slave reinitialization establishes a fresh state");
    {
        struct modbus_rtu_write_single_wire *request =
            (struct modbus_rtu_write_single_wire *)(void *)
                fixture.wire.rtu_request;

        *request = (struct modbus_rtu_write_single_wire){
            .id = 0U,
            .cmd = MODBUS_WRITE_SINGLE_REG,
            .addr = CPU_TO_BE16(2U),
            .data = CPU_TO_BE16(0x1234U),
            .crc = 0U,
        };
        request->crc = CPU_TO_LE16(
            modbus_crc(fixture.wire.rtu_request, 6U));
    }
    _reset_observations();
    ASSERT(_process_rtu_request(&fixture.rtu_slave.object,
                                fixture.wire.rtu_request,
                                sizeof(fixture.wire.rtu_request)) == 0 &&
               g_write_count == 1U && g_tx_count == 0U,
           "reinitialized RTU slave remains usable");

    (void)memset(&fixture.tcp_master.object, 0xA5,
                 sizeof(fixture.tcp_master.object));
    ASSERT(modbus_tcp_master_init(&fixture.tcp_master.object,
                                  &tcp_master_first) == 0,
           "initialize arbitrary TCP master storage");
    execute.data = &fixture.wire.tcp_value;
    execute.id = 1U;
    ASSERT(modbus_tcp_master_execution(&fixture.tcp_master.object,
                                       &execute) == 0 &&
               fixture.tcp_master.object.has_execute,
           "create TCP master runtime state before reinitialization");
    ASSERT(modbus_tcp_master_init(&fixture.tcp_master.object,
                                  &tcp_master_second) == 0,
           "reinitialize TCP master from an external config");
    ASSERT(fixture.tcp_master.object.config.interval == 6U &&
               fixture.tcp_master.object.config.on_completion ==
                   _on_tcp_completion &&
               !fixture.tcp_master.object.has_execute &&
               fixture.tcp_master.object.next_transaction_id == 1U &&
               fixture.tcp_master.object.active_transaction_id == 0U &&
               fixture.tcp_master.object.rx_length == 0U &&
               fixture.tcp_master.object.timeout == 0U &&
               fixture.tcp_master.object.interval == 0U &&
               memcmp(fixture.tcp_master.object.buffer.bytes,
                      fixture.wire.zeros,
                      sizeof(fixture.tcp_master.object.buffer)) == 0,
           "TCP master reinitialization establishes a fresh state");
    execute.id = 0U;
    _reset_observations();
    ASSERT(modbus_tcp_master_execution(&fixture.tcp_master.object,
                                       &execute) == 0 &&
               g_tx_count == 1U,
           "reinitialized TCP master starts a request");
    ASSERT(modbus_tcp_master_on_recv(&fixture.tcp_master.object,
                                     g_tx, g_tx_len) == 0 &&
               g_completion_count == 1U && g_completion_error == 0 &&
               !fixture.tcp_master.object.has_execute,
           "reinitialized TCP master completes a request");

    (void)memset(&fixture.tcp_slave.object, 0xA5,
                 sizeof(fixture.tcp_slave.object));
    ASSERT(modbus_tcp_slave_init(&fixture.tcp_slave.object,
                                 &tcp_slave_first) == 0,
           "initialize arbitrary TCP slave storage");
    ASSERT(modbus_tcp_slave_on_recv(&fixture.tcp_slave.object,
                                    fixture.wire.tcp_request, 3U) == 0 &&
               fixture.tcp_slave.object.rx_length == 3U,
           "create TCP slave runtime state before reinitialization");
    ASSERT(modbus_tcp_slave_init(&fixture.tcp_slave.object,
                                 &tcp_slave_second) == 0,
           "reinitialize TCP slave from an external config");
    ASSERT(modbus_tcp_slave_create_node(&fixture.tcp_slave.object, 0U,
                                        NULL, _on_write) != NULL,
           "reinitialize TCP slave root node");
    ASSERT(fixture.tcp_slave.object.rx_length == 0U &&
               fixture.tcp_slave.object.slave.slave.owner ==
                   &fixture.tcp_slave.object.slave &&
               memcmp(fixture.tcp_slave.object.rx_buffer.bytes,
                      fixture.wire.zeros,
                      sizeof(fixture.tcp_slave.object.rx_buffer)) == 0 &&
               memcmp(fixture.tcp_slave.object.tx_buffer.bytes,
                      fixture.wire.zeros,
                      sizeof(fixture.tcp_slave.object.tx_buffer)) == 0,
           "TCP slave reinitialization establishes a fresh state");
    (void)_build_tcp_adu(fixture.wire.tcp_request, 1U, 0U,
                         tcp_write_pdu, sizeof(tcp_write_pdu));
    _reset_observations();
    ASSERT(modbus_tcp_slave_on_recv(&fixture.tcp_slave.object,
                                    fixture.wire.tcp_request,
                                    sizeof(fixture.wire.tcp_request)) == 0 &&
               g_write_count == 1U && g_tx_count == 1U,
           "reinitialized TCP slave remains usable");

    PASS("transport_reinitialization");
    return true;
}

/// @brief 校验静态节点与动态节点的归属规则。
/// @return 当挂接、移除与销毁都保持归属关系时返回 true。
static bool test_registry_ownership(void)
{
    struct modbus_slave_root root;
    struct modbus_slave_root other_root;
    struct modbus_slave static_node;
    modbus_slave_t dynamic_node;
    modbus_slave_t duplicate;

    ASSERT(modbus_slave_root_init(&root, NULL, NULL) == 0 &&
               modbus_slave_root_init(&other_root, NULL, NULL) == 0 &&
               modbus_slave_node_init(&static_node, 7U, _on_read,
                                      _on_write) == 0,
           "initialize standalone registry");
    ASSERT(modbus_slave_add_node(&root, &static_node) == 0,
           "add static node");
    ASSERT(modbus_slave_add_node(&other_root, &static_node) == EEXIST &&
               static_node.owner == &root &&
               modbus_slave_find_node(&other_root, 7U) == NULL,
           "owned node cannot be linked into another root");
    ASSERT(modbus_slave_node_create(&root, 7U, _on_read, _on_write) == NULL,
           "create cannot claim a static duplicate");
    ASSERT(modbus_slave_delete_node(&root, 7U) == EPERM,
           "delete cannot free a static node");
    ASSERT(modbus_slave_find_node(&root, 7U) == &static_node,
           "failed static delete leaves registry intact");
    ASSERT(modbus_slave_remove_node(&root, 7U) == 0 &&
               static_node.owner == NULL,
           "remove releases static ownership");
    ASSERT(modbus_slave_add_node(&other_root, &static_node) == 0 &&
               modbus_slave_remove_node(&other_root, 7U) == 0 &&
               static_node.owner == NULL,
           "released static node can move to another root");
    dynamic_node = modbus_slave_node_create(
        &root, 8U, _on_read, _on_write);
    duplicate = modbus_slave_node_create(&root, 8U, NULL, NULL);
    ASSERT(dynamic_node != NULL && duplicate == dynamic_node &&
               dynamic_node->on_read == NULL &&
               dynamic_node->on_write == NULL,
           "dynamic duplicate updates the existing owned node");
    ASSERT(modbus_slave_delete_node(&root, 8U) == 0 &&
               modbus_slave_find_node(&root, 8U) == NULL,
           "delete releases dynamic node ownership and storage");

    PASS("registry_ownership");
    return true;
}

/// @brief 校验 RTU 主站的广播写无需响应即可完成。
/// @return 当每个受支持的广播写都恰好完成一次时返回 true。
static bool test_rtu_master_broadcast_semantics(void)
{
    struct modbus_rtu_master master;
    const struct modbus_rtu_master_config config = {
        .interval = 1U,
        .on_send = _on_broadcast_send,
        .on_completion = _on_rtu_completion,
    };
    uint16_t data[MODBUS_MAX_WRITE_COILS] = {0};
    struct modbus_execute execute = {
        .id = 0U,
        .timeout = 0U,
        .addr = 0U,
        .len = 1U,
        .data = data,
    };
    static const struct
    {
        modbus_cmd_t command;
        uint16_t quantity;
    } writes[] = {
        {MODBUS_WRITE_SINGLE_COIL, 1U},
        {MODBUS_WRITE_SINGLE_REG, 1U},
        {MODBUS_WRITE_MUL_COILS, MODBUS_MAX_WRITE_COILS},
        {MODBUS_WRITE_MUL_REGS, MODBUS_MAX_WRITE_REGS},
    };
    static const modbus_cmd_t rejected[] = {
        MODBUS_READ_COIL,
        MODBUS_READ_INPUT_COIL,
        MODBUS_READ_REGS,
        MODBUS_READ_INPUT_REGS,
        MODBUS_READ_WRITE_REGS,
    };

    for (uint32_t i = 0U; i < MODBUS_MAX_WRITE_COILS; i++)
    {
        data[i] = (uint16_t)(i + 1U);
    }
    g_broadcast_master = &master;
    ASSERT(modbus_rtu_master_init(&master, &config) == 0,
           "initialize broadcast master");
    for (uint32_t i = 0U; i < sizeof(writes) / sizeof(writes[0]); i++)
    {
        _reset_observations();
        g_broadcast_receive_result = ENODEV;
        execute.cmd = writes[i].command;
        execute.len = writes[i].quantity;
        ASSERT(modbus_rtu_master_execution(&master, &execute) == 0,
               "start supported broadcast write");
        ASSERT(g_tx_count == 1U && g_completion_count == 1U &&
                   g_completion_error == 0 &&
                   g_broadcast_receive_result == 0 &&
                   !master.has_execute && master.length == 0U,
               "broadcast ignores response bytes and completes exactly once");
    }
    for (uint32_t i = 0U; i < sizeof(rejected) / sizeof(rejected[0]); i++)
    {
        _reset_observations();
        execute.cmd = rejected[i];
        execute.len = 1U;
        execute.read_len = 1U;
        execute.write_len = 1U;
        execute.read_data = data;
        execute.write_data = data;
        ASSERT(modbus_rtu_master_execution(&master, &execute) == EINVAL,
               "reject broadcast operation requiring a response");
        ASSERT(g_tx_count == 0U && g_completion_count == 0U &&
                   !master.has_execute,
               "rejected broadcast has no effects");
        execute.cmd = MODBUS_WRITE_SINGLE_REG;
        ASSERT(modbus_rtu_master_execution(&master, &execute) == 0 &&
                   g_tx_count == 1U && g_completion_count == 1U,
               "broadcast master recovers after rejection");
    }

    PASS("rtu_master_broadcast_semantics");
    return true;
}

/// @brief 在 RTU 从站上穷举广播写的取值与数量范围。
/// @return 当写操作只执行一次且从不发出响应时返回 true。
static bool test_rtu_slave_broadcast_domains(void)
{
    struct modbus_rtu_slave slave;
    const struct modbus_rtu_slave_config config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_read = _on_read,
        .on_write = _on_write,
    };
    uint8_t frame[MODBUS_RTU_BUFFER_SIZE] = {0};
    struct modbus_rtu_write_single_wire *single =
        (struct modbus_rtu_write_single_wire *)(void *)frame;
    struct modbus_rtu_write_multiple_coils_wire *coils =
        (struct modbus_rtu_write_multiple_coils_wire *)(void *)frame;
    struct modbus_rtu_write_multiple_registers_wire *registers =
        (struct modbus_rtu_write_multiple_registers_wire *)(void *)frame;

    ASSERT(modbus_rtu_slave_init(&slave, &config) == 0,
           "initialize broadcast slave");

    for (uint32_t value = 0U; value <= UINT16_MAX; value++)
    {
        single->id = 0U;
        single->cmd = MODBUS_WRITE_SINGLE_COIL;
        single->addr = CPU_TO_BE16(0U);
        single->data = CPU_TO_BE16((uint16_t)value);
        single->crc = CPU_TO_LE16(modbus_crc(frame, 6U));
        _reset_observations();
        ASSERT(_process_rtu_request(&slave, frame, 8U) == 0,
               "process every broadcast FC05 value");
        ASSERT(g_tx_count == 0U,
               "broadcast FC05 never emits success or exception");
        ASSERT(g_write_count ==
                   (((value == 0U) || (value == 0xFF00U)) ? 1U : 0U),
               "broadcast FC05 accepts only the two defined values");

        if ((value != 0U) && (value != 0xFF00U))
        {
            single->data = CPU_TO_BE16(0U);
            single->crc = CPU_TO_LE16(modbus_crc(frame, 6U));
            _reset_observations();
            ASSERT(_process_rtu_request(&slave, frame, 8U) == 0 &&
                       g_write_count == 1U && g_tx_count == 0U,
                   "valid broadcast FC05 recovers after every invalid value");
        }
    }

    for (uint32_t value = 0U; value <= UINT16_MAX; value++)
    {
        single->id = 0U;
        single->cmd = MODBUS_WRITE_SINGLE_REG;
        single->addr = CPU_TO_BE16(0U);
        single->data = CPU_TO_BE16((uint16_t)value);
        single->crc = CPU_TO_LE16(modbus_crc(frame, 6U));
        _reset_observations();
        ASSERT(_process_rtu_request(&slave, frame, 8U) == 0 &&
                   g_write_count == 1U && g_last_write == (uint16_t)value &&
                   g_tx_count == 0U,
               "every broadcast FC06 value executes without response");
    }

    for (uint32_t quantity = 1U; quantity <= MODBUS_MAX_WRITE_COILS;
         quantity++)
    {
        const uint32_t byte_count = (quantity + 7U) / 8U;
        const uint32_t frame_length = 9U + byte_count;

        (void)memset(frame, 0, frame_length);
        coils->id = 0U;
        coils->cmd = MODBUS_WRITE_MUL_COILS;
        coils->addr = CPU_TO_BE16(0U);
        coils->len = CPU_TO_BE16((uint16_t)quantity);
        coils->cnt = (uint8_t)byte_count;
        ((struct modbus_rtu_crc_wire *)(void *)
             &coils->data[byte_count])->crc = CPU_TO_LE16(
            modbus_crc(frame, (uint16_t)(7U + byte_count)));
        _reset_observations();
        ASSERT(_process_rtu_request(&slave, frame, frame_length) == 0 &&
                   g_write_count == quantity && g_tx_count == 0U,
               "every broadcast FC0F quantity executes without response");
    }

    for (uint32_t quantity = 1U; quantity <= MODBUS_MAX_WRITE_REGS;
         quantity++)
    {
        const uint32_t byte_count = quantity * 2U;
        const uint32_t frame_length = 9U + byte_count;

        (void)memset(frame, 0, frame_length);
        registers->id = 0U;
        registers->cmd = MODBUS_WRITE_MUL_REGS;
        registers->addr = CPU_TO_BE16(0U);
        registers->len = CPU_TO_BE16((uint16_t)quantity);
        registers->cnt = (uint8_t)byte_count;
        for (uint32_t index = 0U; index < quantity; index++)
        {
            registers->data[index] = CPU_TO_BE16((uint16_t)index);
        }
        ((struct modbus_rtu_crc_wire *)(void *)
             &frame[7U + byte_count])->crc = CPU_TO_LE16(
            modbus_crc(frame, (uint16_t)(7U + byte_count)));
        _reset_observations();
        ASSERT(_process_rtu_request(&slave, frame, frame_length) == 0 &&
                   g_write_count == quantity && g_tx_count == 0U,
               "every broadcast FC10 quantity executes without response");
    }

    PASS("rtu_slave_broadcast_domains");
    return true;
}

/// @brief 通过标量回调穷举 FC0F 与 FC10 的数量边界。
/// @return 当 RTU 与 TCP 恰好接受协议规定的数量范围时返回 true。
static bool test_multi_write_scalar_quantity_domains(void)
{
    struct modbus_rtu_slave rtu_slave;
    struct modbus_tcp_slave tcp_slave;
    struct modbus_slave rtu_node;
    struct modbus_slave tcp_node;
    const struct modbus_rtu_slave_config rtu_config = {
        .interval = 1U,
        .on_send = _on_send,

    };
    const struct modbus_tcp_slave_config tcp_config = {
        .on_send = _on_send,

        .on_disconnect = _on_slave_disconnect,
    };
    uint8_t rtu_request[MODBUS_RTU_BUFFER_SIZE];
    uint8_t tcp_request[MODBUS_TCP_BUFFER_SIZE];

    ASSERT(modbus_rtu_slave_init(&rtu_slave, &rtu_config) == 0 &&
               modbus_slave_node_init(&rtu_node, 1U, _on_read, _on_write) ==
                   0 &&
               modbus_rtu_slave_add_node(&rtu_slave, &rtu_node) == 0,
           "initialize RTU multiple-write scalar slave");
    ASSERT(modbus_tcp_slave_init(&tcp_slave, &tcp_config) == 0 &&
               modbus_slave_node_init(&tcp_node, 1U, _on_read, _on_write) ==
                   0 &&
               modbus_tcp_slave_add_node(&tcp_slave, &tcp_node) == 0,
           "initialize TCP multiple-write scalar slave");

    for (uint16_t quantity = 1U; quantity <= MODBUS_MAX_WRITE_COILS;
         quantity++)
    {
        const uint32_t rtu_length = _build_rtu_multi_write(
            rtu_request, MODBUS_WRITE_MUL_COILS, quantity);
        const uint32_t tcp_length = _build_tcp_multi_write(
            tcp_request, MODBUS_WRITE_MUL_COILS, quantity);
        const uint16_t expected_last = (uint16_t)(quantity % 2U);

        _reset_observations();
        ASSERT(_process_rtu_request(&rtu_slave, rtu_request, rtu_length) == 0 &&
                   g_write_count == quantity &&
                   g_last_write_command == MODBUS_WRITE_MUL_COILS &&
                   g_last_write == expected_last && g_tx_count == 1U,
               "every FC0F RTU quantity uses scalar write callbacks");
        _reset_observations();
        ASSERT(modbus_tcp_slave_on_recv(&tcp_slave, tcp_request,
                                        tcp_length) == 0 &&
                   g_write_count == quantity &&
                   g_last_write_command == MODBUS_WRITE_MUL_COILS &&
                   g_last_write == expected_last && g_tx_count == 1U,
               "every FC0F TCP quantity uses scalar write callbacks");
    }

    for (uint16_t quantity = 1U; quantity <= MODBUS_MAX_WRITE_REGS;
         quantity++)
    {
        const uint32_t rtu_length = _build_rtu_multi_write(
            rtu_request, MODBUS_WRITE_MUL_REGS, quantity);
        const uint32_t tcp_length = _build_tcp_multi_write(
            tcp_request, MODBUS_WRITE_MUL_REGS, quantity);
        const uint16_t expected_last =
            (uint16_t)(0x2000U + quantity - 1U);

        _reset_observations();
        ASSERT(_process_rtu_request(&rtu_slave, rtu_request, rtu_length) == 0 &&
                   g_write_count == quantity &&
                   g_last_write_command == MODBUS_WRITE_MUL_REGS &&
                   g_last_write == expected_last && g_tx_count == 1U,
               "every FC10 RTU quantity uses scalar write callbacks");
        _reset_observations();
        ASSERT(modbus_tcp_slave_on_recv(&tcp_slave, tcp_request,
                                        tcp_length) == 0 &&
                   g_write_count == quantity &&
                   g_last_write_command == MODBUS_WRITE_MUL_REGS &&
                   g_last_write == expected_last && g_tx_count == 1U,
               "every FC10 TCP quantity uses scalar write callbacks");
    }

    PASS("multi_write_scalar_quantity_domains");
    return true;
}

/// @brief 通过标量回调穷举 FC17 的读写数量边界。
/// @return 当各数量下的回调计数与命令值都吻合时返回 true。
static bool test_fc17_scalar_quantity_domains(void)
{
    struct modbus_rtu_slave rtu_slave;
    struct modbus_tcp_slave tcp_slave;
    struct modbus_slave rtu_node;
    struct modbus_slave tcp_node;
    const struct modbus_rtu_slave_config rtu_config = {
        .interval = 1U,
        .on_send = _on_send,

    };
    const struct modbus_tcp_slave_config tcp_config = {
        .on_send = _on_send,

        .on_disconnect = _on_slave_disconnect,
    };
    uint8_t rtu_request[MODBUS_RTU_BUFFER_SIZE];
    uint8_t tcp_request[MODBUS_TCP_BUFFER_SIZE];

    ASSERT(modbus_rtu_slave_init(&rtu_slave, &rtu_config) == 0 &&
               modbus_slave_node_init(&rtu_node, 1U, _on_read, _on_write) ==
                   0 &&
               modbus_rtu_slave_add_node(&rtu_slave, &rtu_node) == 0,
           "initialize RTU FC17 scalar slave");
    ASSERT(modbus_tcp_slave_init(&tcp_slave, &tcp_config) == 0 &&
               modbus_slave_node_init(&tcp_node, 1U, _on_read, _on_write) ==
                   0 &&
               modbus_tcp_slave_add_node(&tcp_slave, &tcp_node) == 0,
           "initialize TCP FC17 scalar slave");

    for (uint16_t read_quantity = 1U;
         read_quantity <= MODBUS_MAX_RW_READ_REGS; read_quantity++)
    {
        const uint32_t rtu_length =
            _build_rtu_fc17(rtu_request, read_quantity, 1U);
        const uint32_t tcp_length =
            _build_tcp_fc17(tcp_request, read_quantity, 1U);

        _reset_observations();
        ASSERT(_process_rtu_request(&rtu_slave, rtu_request, rtu_length) == 0 &&
                   g_write_count == 1U && g_read_count == read_quantity &&
                   g_last_write_command == MODBUS_READ_WRITE_REGS &&
                   g_last_read_command == MODBUS_READ_WRITE_REGS &&
                   g_tx_count == 1U,
               "every FC17 RTU read quantity uses scalar FC17 callbacks");
        _reset_observations();
        ASSERT(modbus_tcp_slave_on_recv(&tcp_slave, tcp_request,
                                        tcp_length) == 0 &&
                   g_write_count == 1U && g_read_count == read_quantity &&
                   g_last_write_command == MODBUS_READ_WRITE_REGS &&
                   g_last_read_command == MODBUS_READ_WRITE_REGS &&
                   g_tx_count == 1U,
               "every FC17 TCP read quantity uses scalar FC17 callbacks");
    }

    for (uint16_t write_quantity = 1U;
         write_quantity <= MODBUS_MAX_RW_WRITE_REGS; write_quantity++)
    {
        const uint32_t rtu_length =
            _build_rtu_fc17(rtu_request, 1U, write_quantity);
        const uint32_t tcp_length =
            _build_tcp_fc17(tcp_request, 1U, write_quantity);

        _reset_observations();
        ASSERT(_process_rtu_request(&rtu_slave, rtu_request, rtu_length) == 0 &&
                   g_write_count == write_quantity && g_read_count == 1U &&
                   g_last_write_command == MODBUS_READ_WRITE_REGS &&
                   g_last_read_command == MODBUS_READ_WRITE_REGS &&
                   g_tx_count == 1U,
               "every FC17 RTU write quantity uses scalar FC17 callbacks");
        _reset_observations();
        ASSERT(modbus_tcp_slave_on_recv(&tcp_slave, tcp_request,
                                        tcp_length) == 0 &&
                   g_write_count == write_quantity && g_read_count == 1U &&
                   g_last_write_command == MODBUS_READ_WRITE_REGS &&
                   g_last_read_command == MODBUS_READ_WRITE_REGS &&
                   g_tx_count == 1U,
               "every FC17 TCP write quantity uses scalar FC17 callbacks");
    }

    PASS("fc17_scalar_quantity_domains");
    return true;
}

/// @brief 校验单个 RTU 读线圈命令拒绝一切非零填充模式。
/// @param command [in] FC01 或 FC02 功能码。
/// @return 当所有非法填充都被拒绝且零填充被接受时返回 true。
static bool _test_rtu_master_padding_command(modbus_cmd_t command)
{
    struct modbus_rtu_master master;
    const struct modbus_rtu_master_config config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_completion = _on_rtu_completion,
    };
    uint16_t output[8];
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = command,
        .timeout = 10U,
        .addr = 0U,
        .data = output,
    };
    uint8_t response[6] = {1U, 0U, 1U, 0U, 0U, 0U};

    ASSERT(modbus_rtu_master_init(&master, &config) == 0,
           "initialize RTU padding master");
    response[1] = (uint8_t)command;
    for (uint32_t used_bits = 1U; used_bits < 8U; used_bits++)
    {
        const uint32_t padding_bits = 8U - used_bits;
        uint8_t pattern_max = 0U;

        U8_SET_FIELD(pattern_max, used_bits, padding_bits, UINT8_MAX);

        execute.len = (uint16_t)used_bits;
        for (uint32_t pattern = 1U; pattern <= pattern_max; pattern++)
        {
            for (uint32_t i = 0U; i < 8U; i++)
            {
                output[i] = 0xA5A5U;
            }
            _reset_observations();
            ASSERT(modbus_rtu_master_execution(&master, &execute) == 0,
                   "start RTU padding request");
            response[3] = _coil_byte((uint8_t)used_bits,
                                     (uint8_t)pattern);
            ((struct modbus_rtu_crc_wire *)(void *)&response[4])->crc =
                CPU_TO_LE16(modbus_crc(response, 4U));
            ASSERT(modbus_rtu_master_on_recv(&master, response,
                                             sizeof(response)) == 0 &&
                       modbus_rtu_master_on_step(&master, 1U) == 0,
                   "process malformed RTU coil response");
            ASSERT(g_completion_count == 1U &&
                       g_completion_error == EINVAL,
                   "RTU master rejects nonzero coil padding");
            for (uint32_t i = 0U; i < used_bits; i++)
            {
                ASSERT(output[i] == 0xA5A5U,
                       "RTU padding rejection preserves output");
            }

            _reset_observations();
            ASSERT(modbus_rtu_master_execution(&master, &execute) == 0,
                   "restart RTU request after padding rejection");
            response[3] = _coil_byte((uint8_t)used_bits, 0U);
            ((struct modbus_rtu_crc_wire *)(void *)&response[4])->crc =
                CPU_TO_LE16(modbus_crc(response, 4U));
            ASSERT(modbus_rtu_master_on_recv(&master, response,
                                             sizeof(response)) == 0 &&
                       modbus_rtu_master_on_step(&master, 1U) == 0 &&
                       g_completion_count == 1U &&
                       g_completion_error == 0,
                   "RTU master recovers with zero padding");
        }
    }
    return true;
}

/// @brief 校验单个 TCP 读线圈命令拒绝一切非零填充模式。
/// @param command [in] FC01 或 FC02 功能码。
/// @return 当所有非法填充都被拒绝且零填充被接受时返回 true。
static bool _test_tcp_master_padding_command(modbus_cmd_t command)
{
    struct modbus_tcp_master master;
    const struct modbus_tcp_master_config config = {
        .interval = 0U,
        .on_send = _on_send,
        .on_completion = _on_tcp_completion,
        .on_disconnect = _on_master_disconnect,
    };
    uint16_t output[8];
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = command,
        .timeout = 10U,
        .addr = 0U,
        .data = output,
    };
    uint8_t pdu[3] = {0U, 1U, 0U};
    uint8_t response[10];

    ASSERT(modbus_tcp_master_init(&master, &config) == 0,
           "initialize TCP padding master");
    pdu[0] = (uint8_t)command;
    for (uint32_t used_bits = 1U; used_bits < 8U; used_bits++)
    {
        const uint32_t padding_bits = 8U - used_bits;
        uint8_t pattern_max = 0U;

        U8_SET_FIELD(pattern_max, used_bits, padding_bits, UINT8_MAX);

        execute.len = (uint16_t)used_bits;
        for (uint32_t pattern = 1U; pattern <= pattern_max; pattern++)
        {
            for (uint32_t i = 0U; i < 8U; i++)
            {
                output[i] = 0xA5A5U;
            }
            _reset_observations();
            ASSERT(modbus_tcp_master_execution(&master, &execute) == 0,
                   "start TCP padding request");
            pdu[2] = _coil_byte((uint8_t)used_bits, (uint8_t)pattern);
            (void)_build_tcp_adu(response, master.active_transaction_id, 1U,
                                 pdu, sizeof(pdu));
            ASSERT(modbus_tcp_master_on_recv(&master, response,
                                             sizeof(response)) == 0,
                   "process malformed TCP coil response");
            ASSERT(g_completion_count == 1U &&
                       g_completion_error == EINVAL,
                   "TCP master rejects nonzero coil padding");
            for (uint32_t i = 0U; i < used_bits; i++)
            {
                ASSERT(output[i] == 0xA5A5U,
                       "TCP padding rejection preserves output");
            }

            _reset_observations();
            ASSERT(modbus_tcp_master_execution(&master, &execute) == 0,
                   "restart TCP request after padding rejection");
            pdu[2] = _coil_byte((uint8_t)used_bits, 0U);
            (void)_build_tcp_adu(response, master.active_transaction_id, 1U,
                                 pdu, sizeof(pdu));
            ASSERT(modbus_tcp_master_on_recv(&master, response,
                                             sizeof(response)) == 0 &&
                       g_completion_count == 1U &&
                       g_completion_error == 0,
                   "TCP master recovers with zero padding");
        }
    }
    return true;
}

/// @brief 校验 RTU 与 TCP 的 FC0F 拒绝一切非零填充模式。
/// @return 当非法填充导致零次写入且能合法恢复时返回 true。
static bool test_slave_coil_padding_domains(void)
{
    struct modbus_rtu_slave rtu_slave;
    struct modbus_tcp_slave tcp_slave;
    struct modbus_slave rtu_node;
    struct modbus_slave tcp_node;
    const struct modbus_rtu_slave_config rtu_config = {
        .interval = 1U,
        .on_send = _on_send,
    };
    const struct modbus_tcp_slave_config tcp_config = {
        .on_send = _on_send,
        .on_disconnect = _on_slave_disconnect,
    };
    uint8_t rtu_request[10] = {
        1U, MODBUS_WRITE_MUL_COILS, 0U, 0U, 0U, 0U, 1U, 0U, 0U, 0U};
    uint8_t tcp_pdu[7] = {
        MODBUS_WRITE_MUL_COILS, 0U, 0U, 0U, 0U, 1U, 0U};
    uint8_t tcp_request[14];
    struct modbus_rtu_write_multiple_coils_wire *rtu_view =
        (struct modbus_rtu_write_multiple_coils_wire *)(void *)rtu_request;
    struct modbus_tcp_write_multiple_wire *tcp_view =
        (struct modbus_tcp_write_multiple_wire *)(void *)tcp_pdu;

    ASSERT(modbus_rtu_slave_init(&rtu_slave, &rtu_config) == 0 &&
               modbus_slave_node_init(&rtu_node, 1U, _on_read, _on_write) ==
                   0 &&
               modbus_rtu_slave_add_node(&rtu_slave, &rtu_node) == 0,
           "initialize RTU padding slave");
    ASSERT(modbus_tcp_slave_init(&tcp_slave, &tcp_config) == 0 &&
               modbus_slave_node_init(&tcp_node, 1U, _on_read, _on_write) ==
                   0 &&
               modbus_tcp_slave_add_node(&tcp_slave, &tcp_node) == 0,
           "initialize TCP padding slave");

    for (uint32_t used_bits = 1U; used_bits < 8U; used_bits++)
    {
        const uint32_t padding_bits = 8U - used_bits;
        uint8_t pattern_max = 0U;

        U8_SET_FIELD(pattern_max, used_bits, padding_bits, UINT8_MAX);

        rtu_view->len = CPU_TO_BE16((uint16_t)used_bits);
        tcp_view->quantity = CPU_TO_BE16((uint16_t)used_bits);
        for (uint32_t pattern = 1U; pattern <= pattern_max; pattern++)
        {
            rtu_view->data[0] = _coil_byte((uint8_t)used_bits,
                                           (uint8_t)pattern);
            ((struct modbus_rtu_crc_wire *)(void *)&rtu_request[8])->crc =
                CPU_TO_LE16(modbus_crc(rtu_request, 8U));
            _reset_observations();
            ASSERT(_process_rtu_request(&rtu_slave, rtu_request,
                                        sizeof(rtu_request)) == 0,
                   "process malformed RTU FC0F padding");
            ASSERT(g_write_count == 0U && g_tx_count == 1U &&
                       g_tx[2] == MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE,
                   "RTU slave rejects padding before writes");
            rtu_view->data[0] = _coil_byte((uint8_t)used_bits, 0U);
            ((struct modbus_rtu_crc_wire *)(void *)&rtu_request[8])->crc =
                CPU_TO_LE16(modbus_crc(rtu_request, 8U));
            _reset_observations();
            ASSERT(_process_rtu_request(&rtu_slave, rtu_request,
                                        sizeof(rtu_request)) == 0 &&
                       g_write_count == used_bits && g_tx_count == 1U,
                   "RTU slave recovers after padding rejection");

            tcp_view->data[0] = _coil_byte((uint8_t)used_bits,
                                           (uint8_t)pattern);
            (void)_build_tcp_adu(tcp_request, 1U, 1U, tcp_pdu,
                                 sizeof(tcp_pdu));
            _reset_observations();
            ASSERT(modbus_tcp_slave_on_recv(&tcp_slave, tcp_request,
                                            sizeof(tcp_request)) == 0,
                   "process malformed TCP FC0F padding");
            ASSERT(g_write_count == 0U && g_tx_count == 1U &&
                       g_tx[MODBUS_TCP_MBAP_SIZE + 1U] ==
                           MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE,
                   "TCP slave rejects padding before writes");
            tcp_view->data[0] = _coil_byte((uint8_t)used_bits, 0U);
            (void)_build_tcp_adu(tcp_request, 2U, 1U, tcp_pdu,
                                 sizeof(tcp_pdu));
            _reset_observations();
            ASSERT(modbus_tcp_slave_on_recv(&tcp_slave, tcp_request,
                                            sizeof(tcp_request)) == 0 &&
                       g_write_count == used_bits && g_tx_count == 1U,
                   "TCP slave recovers after padding rejection");
        }
    }

    PASS("slave_coil_padding_domains");
    return true;
}

/// @brief 校验两个主站拒绝一切非零的 FC01 与 FC02 填充模式。
/// @return 当四种命令与传输组合全部通过时返回 true。
static bool test_master_coil_padding_domains(void)
{
    ASSERT(_test_rtu_master_padding_command(MODBUS_READ_COIL),
           "RTU FC01 padding domain");
    ASSERT(_test_rtu_master_padding_command(MODBUS_READ_INPUT_COIL),
           "RTU FC02 padding domain");
    ASSERT(_test_tcp_master_padding_command(MODBUS_READ_COIL),
           "TCP FC01 padding domain");
    ASSERT(_test_tcp_master_padding_command(MODBUS_READ_INPUT_COIL),
           "TCP FC02 padding domain");

    PASS("master_coil_padding_domains");
    return true;
}

/// @brief 校验每个公开的缓冲区视图都在其精确尾部提交数据。
/// @return 当零拷贝尾部提交保留每一个被提供的字节时返回 true。
static bool test_exact_tail_buffer_commits(void)
{
    struct
    {
        struct modbus_rtu_master rtu_master;
        struct modbus_rtu_slave rtu_slave;
        struct modbus_tcp_master tcp_master;
        uint16_t rtu_output;
        uint16_t tcp_output;
    } fixture = {0};
    const struct modbus_rtu_master_config rtu_master_config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_completion = _on_rtu_completion,
    };
    const struct modbus_rtu_slave_config rtu_slave_config = {
        .interval = 1U,
        .on_send = _on_send,
    };
    const struct modbus_tcp_master_config tcp_master_config = {
        .interval = 0U,
        .on_send = _on_send,
        .on_completion = _on_tcp_completion,
        .on_disconnect = _on_master_disconnect,
    };
    const uint8_t prefix[] = {0x11U, 0x22U};
    const uint8_t suffix[] = {0x33U, 0x44U, 0x55U};
    struct modbus_execute rtu_execute = {
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 10U,
        .addr = 0U,
        .len = 1U,
        .data = &fixture.rtu_output,
    };
    struct modbus_execute tcp_execute = rtu_execute;
    uint8_t *tail;

    tcp_execute.data = &fixture.tcp_output;
    ASSERT(modbus_rtu_master_init(&fixture.rtu_master,
                                  &rtu_master_config) == 0 &&
               modbus_rtu_slave_init(&fixture.rtu_slave,
                                     &rtu_slave_config) == 0 &&
               modbus_tcp_master_init(&fixture.tcp_master,
                                      &tcp_master_config) == 0,
           "initialize exact-tail transport fixtures");

    _reset_observations();
    ASSERT(modbus_rtu_master_execution(&fixture.rtu_master, &rtu_execute) ==
                   0 &&
               modbus_rtu_master_on_recv(&fixture.rtu_master, prefix,
                                         sizeof(prefix)) == 0,
           "prime RTU master receive tail");
    tail = (uint8_t *)modbus_rtu_master_buffer_addr(&fixture.rtu_master);
    ASSERT(tail == &fixture.rtu_master.buffer.bytes[sizeof(prefix)],
           "RTU master exposes the exact receive tail");
    (void)memcpy(tail, suffix, sizeof(suffix));
    ASSERT(modbus_rtu_master_on_recv(&fixture.rtu_master, tail,
                                     sizeof(suffix)) == 0 &&
               fixture.rtu_master.length ==
                   sizeof(prefix) + sizeof(suffix) &&
               memcmp(fixture.rtu_master.buffer.bytes, prefix,
                      sizeof(prefix)) ==
                   0 &&
               memcmp(&fixture.rtu_master.buffer.bytes[sizeof(prefix)], suffix,
                      sizeof(suffix)) == 0,
           "RTU master commits an exact-tail direct receive");

    ASSERT(modbus_rtu_slave_on_recv(&fixture.rtu_slave, prefix,
                                    sizeof(prefix)) == 0,
           "prime RTU slave receive tail");
    tail = (uint8_t *)modbus_rtu_slave_buffer_addr(&fixture.rtu_slave);
    ASSERT(tail == &fixture.rtu_slave.buffer.bytes[sizeof(prefix)],
           "RTU slave exposes the exact receive tail");
    (void)memcpy(tail, suffix, sizeof(suffix));
    ASSERT(modbus_rtu_slave_on_recv(&fixture.rtu_slave, tail,
                                    sizeof(suffix)) == 0 &&
               fixture.rtu_slave.length ==
                   sizeof(prefix) + sizeof(suffix) &&
               memcmp(fixture.rtu_slave.buffer.bytes, prefix,
                      sizeof(prefix)) ==
                   0 &&
               memcmp(&fixture.rtu_slave.buffer.bytes[sizeof(prefix)], suffix,
                      sizeof(suffix)) == 0,
           "RTU slave commits an exact-tail direct receive");

    ASSERT(modbus_tcp_master_execution(&fixture.tcp_master, &tcp_execute) ==
                   0 &&
               modbus_tcp_master_on_recv(&fixture.tcp_master, prefix,
                                         sizeof(prefix)) == 0,
           "prime TCP master receive tail");
    tail = (uint8_t *)modbus_tcp_master_buffer_addr(&fixture.tcp_master);
    ASSERT(tail == &fixture.tcp_master.buffer.bytes[sizeof(prefix)],
           "TCP master exposes the exact receive tail");
    (void)memcpy(tail, suffix, sizeof(suffix));
    ASSERT(modbus_tcp_master_on_recv(&fixture.tcp_master, tail,
                                     sizeof(suffix)) == 0 &&
               fixture.tcp_master.rx_length ==
                   sizeof(prefix) + sizeof(suffix) &&
               memcmp(fixture.tcp_master.buffer.bytes, prefix,
                      sizeof(prefix)) ==
                   0 &&
               memcmp(&fixture.tcp_master.buffer.bytes[sizeof(prefix)], suffix,
                      sizeof(suffix)) == 0,
           "TCP master commits an exact-tail direct receive");

    ASSERT(modbus_rtu_master_stop(&fixture.rtu_master) == 0 &&
               modbus_rtu_slave_stop(&fixture.rtu_slave) == 0 &&
               modbus_tcp_master_stop(&fixture.tcp_master) == 0,
           "stop exact-tail transport fixtures");
    PASS("exact_tail_buffer_commits");
    return true;
}

/// @brief 当致命的 MBAP 尾部紧随一个已完成的 TCP 响应之后时，保留该响应。
/// @return 当完成与致命断连都恰好送达一次时返回 true。
static bool test_tcp_completion_with_fatal_tail(void)
{
    struct modbus_tcp_master master;
    const struct modbus_tcp_master_config config = {
        .interval = 0U,
        .on_send = _on_send,
        .on_completion = _on_tcp_completion,
        .on_disconnect = _on_master_disconnect,
    };
    const uint8_t response_pdu[] = {
        MODBUS_READ_REGS, 2U, 0x12U, 0x34U};
    const struct modbus_tcp_mbap_wire fatal_header = {
        .transaction_id = CPU_TO_BE16(0x4321U),
        .protocol_id = CPU_TO_BE16(1U),
        .length = CPU_TO_BE16(2U),
        .unit_id = 1U,
    };
    uint8_t stream[MODBUS_TCP_MBAP_SIZE + sizeof(response_pdu) +
                   sizeof(fatal_header)];
    uint16_t output = 0xA5A5U;
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 10U,
        .addr = 0U,
        .len = 1U,
        .data = &output,
    };
    uint32_t valid_length;

    ASSERT(modbus_tcp_master_init(&master, &config) == 0,
           "initialize TCP fatal-tail master");
    _reset_observations();
    ASSERT(modbus_tcp_master_execution(&master, &execute) == 0,
           "start TCP fatal-tail request");
    valid_length = _build_tcp_adu(stream, master.active_transaction_id, 1U,
                                  response_pdu, sizeof(response_pdu));
    (void)memcpy(&stream[valid_length], &fatal_header,
                 sizeof(fatal_header));
    ASSERT(modbus_tcp_master_on_recv(&master, stream, sizeof(stream)) ==
                   EINVAL,
           "fatal MBAP tail terminates the connection");
    ASSERT(output == 0x1234U && g_completion_count == 1U &&
               g_completion_error == 0 && g_disconnect_count == 1U &&
               g_disconnect_error == EINVAL && g_stopped_in_disconnect &&
               master.stopped && !master.has_execute &&
               master.rx_length == 0U,
           "completed response and fatal disconnect are each reported once");
    ASSERT(modbus_tcp_master_on_recv(&master, stream, valid_length) ==
                   ENODEV &&
               g_completion_count == 1U && g_disconnect_count == 1U,
           "stopped master rejects the tail without duplicate callbacks");

    ASSERT(modbus_tcp_master_init(&master, &config) == 0,
           "reinitialize TCP master after fatal tail");
    output = 0U;
    _reset_observations();
    ASSERT(modbus_tcp_master_execution(&master, &execute) == 0,
           "restart TCP request after fatal tail");
    valid_length = _build_tcp_adu(stream, master.active_transaction_id, 1U,
                                  response_pdu, sizeof(response_pdu));
    ASSERT(modbus_tcp_master_on_recv(&master, stream, valid_length) == 0 &&
               output == 0x1234U && g_completion_count == 1U &&
               g_completion_error == 0 && g_disconnect_count == 0U &&
               !master.stopped,
           "reinitialized TCP master completes the next valid response");

    PASS("tcp_completion_with_fatal_tail");
    return true;
}

/// @brief 在 API 与线上输入中拒绝所有保留的 RTU 单元标识符。
/// @return 当 248 至 255 的 ID 不产生协议副作用时返回 true。
static bool test_rtu_unit_id_domain(void)
{
    struct
    {
        struct modbus_rtu_master master;
        struct modbus_rtu_slave slave;
        struct modbus_slave invalid_node;
        struct modbus_slave valid_node;
        uint16_t value;
        uint8_t frame[8];
    } fixture = {0};
    const struct modbus_rtu_master_config master_config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_completion = _on_rtu_completion,
    };
    const struct modbus_rtu_slave_config slave_config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_read = _on_read,
        .on_write = _on_write,
    };
    struct modbus_execute execute = {
        .id = 248U,
        .cmd = MODBUS_WRITE_SINGLE_REG,
        .timeout = 10U,
        .addr = 0U,
        .len = 1U,
        .data = &fixture.value,
    };
    struct modbus_rtu_write_single_wire *wire =
        (struct modbus_rtu_write_single_wire *)(void *)fixture.frame;

    fixture.value = 0x1234U;
    ASSERT(modbus_rtu_master_init(&fixture.master, &master_config) == 0 &&
               modbus_rtu_slave_init(&fixture.slave, &slave_config) == 0,
           "initialize RTU unit-ID fixtures");
    for (uint32_t id = 248U; id <= UINT8_MAX; id++)
    {
        execute.id = (uint8_t)id;
        _reset_observations();
        ASSERT(modbus_rtu_master_execution(&fixture.master, &execute) ==
                       EINVAL &&
                   g_tx_count == 0U && g_completion_count == 0U &&
                   !fixture.master.has_execute,
               "RTU master rejects every reserved unit ID");

        ASSERT(modbus_slave_node_init(&fixture.invalid_node, (uint8_t)id,
                                      _on_read, _on_write) == 0 &&
                   modbus_rtu_slave_add_node(&fixture.slave,
                                             &fixture.invalid_node) ==
                       EINVAL &&
                   fixture.invalid_node.owner == NULL &&
                   modbus_rtu_slave_create_node(&fixture.slave, (uint8_t)id,
                                                _on_read, _on_write) ==
                       NULL &&
                   modbus_rtu_slave_remove_node(&fixture.slave,
                                                (uint8_t)id) == EINVAL &&
                   modbus_rtu_slave_delete_node(&fixture.slave,
                                                (uint8_t)id) == EINVAL,
               "RTU slave registry rejects every reserved unit ID");

        wire->id = (uint8_t)id;
        wire->cmd = MODBUS_WRITE_SINGLE_REG;
        wire->addr = CPU_TO_BE16(0U);
        wire->data = CPU_TO_BE16(fixture.value);
        wire->crc = CPU_TO_LE16(modbus_crc(fixture.frame, 6U));
        _reset_observations();
        ASSERT(_process_rtu_request(&fixture.slave, fixture.frame,
                                    sizeof(fixture.frame)) == 0 &&
                   g_write_count == 0U && g_tx_count == 0U,
               "RTU slave ignores every reserved wire unit ID");
    }

    execute.id = 247U;
    _reset_observations();
    ASSERT(modbus_rtu_master_execution(&fixture.master, &execute) == 0 &&
               g_tx_count == 1U && fixture.master.has_execute &&
               modbus_rtu_master_stop(&fixture.master) == 0,
           "RTU master accepts the highest valid unit ID");
    ASSERT(modbus_slave_node_init(&fixture.valid_node, 247U, _on_read,
                                  _on_write) == 0 &&
               modbus_rtu_slave_add_node(&fixture.slave,
                                         &fixture.valid_node) == 0,
           "RTU slave registry accepts the highest valid unit ID");
    wire->id = 247U;
    wire->crc = CPU_TO_LE16(modbus_crc(fixture.frame, 6U));
    _reset_observations();
    ASSERT(_process_rtu_request(&fixture.slave, fixture.frame,
                                sizeof(fixture.frame)) == 0 &&
               g_write_count == 1U && g_tx_count == 1U,
           "RTU slave processes the highest valid wire unit ID");

    PASS("rtu_unit_id_domain");
    return true;
}

/// @brief 校验 RTU ADU 在 255、256 与 257 字节处的边界与恢复行为。
/// @return 当 256 字节上限被强制执行且不留下死锁状态时返回 true。
static bool test_rtu_adu_length_boundaries(void)
{
    struct modbus_rtu_slave slave;
    struct modbus_slave node;
    const struct modbus_rtu_slave_config config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_read = _on_read,
        .on_write = _on_write,
    };
    static const uint16_t lengths[] = {255U, 256U, 257U};
    uint8_t frame[257];
    uint8_t valid[8] = {
        1U, MODBUS_READ_REGS, 0U, 0U, 0U, 1U, 0U, 0U};
    uint8_t expected_function = 0x45U;
    uint16_t response_crc;

    U8_SET_FIELD(expected_function, 0U, 1U, 1U);
    ((struct modbus_rtu_crc_wire *)(void *)&valid[6])->crc =
        CPU_TO_LE16(modbus_crc(valid, 6U));
    ASSERT(modbus_rtu_slave_init(&slave, &config) == 0 &&
               modbus_slave_node_init(&node, 1U, _on_read, _on_write) == 0 &&
               modbus_rtu_slave_add_node(&slave, &node) == 0,
           "initialize RTU ADU boundary slave");

    for (uint32_t i = 0U; i < sizeof(lengths) / sizeof(lengths[0]); i++)
    {
        const uint32_t length = lengths[i];
        error_t result;

        (void)memset(frame, 0, length);
        frame[0] = 1U;
        frame[1] = 0x45U;
        ((struct modbus_rtu_crc_wire *)(void *)&frame[length - 2U])->crc =
            CPU_TO_LE16(modbus_crc(frame, (uint16_t)(length - 2U)));
        _reset_observations();
        result = modbus_rtu_slave_on_recv(&slave, frame, length);
        if (length > MODBUS_RTU_BUFFER_SIZE)
        {
            ASSERT(result == EINVAL && slave.length == 0U &&
                       g_tx_count == 0U,
                   "local RTU capacity rejects an oversized boundary frame");
        }
        if (length <= MODBUS_RTU_BUFFER_SIZE)
        {
            ASSERT(result == 0 && modbus_rtu_slave_on_step(&slave, 1U) == 0,
                   "process an RTU protocol-length boundary frame");
            if (length <= 256U)
            {
                (void)memcpy(&response_crc, &g_tx[3], sizeof(response_crc));
                ASSERT(g_tx_count == 1U && g_read_count == 0U &&
                           g_write_count == 0U && g_tx_len == 5U &&
                           g_tx[1] == expected_function &&
                           g_tx[2] == MODBUS_EXCEPTION_ILLEGAL_FUNCTION &&
                           LE16_TO_CPU(response_crc) == modbus_crc(g_tx, 3U),
                       "255/256-byte valid-CRC unknown requests return an exception");
            }
            if (length > 256U)
            {
                ASSERT(g_tx_count == 0U && g_read_count == 0U &&
                           g_write_count == 0U,
                       "257-byte valid-CRC RTU ADU is ignored without effects");
            }
        }

        _reset_observations();
        ASSERT(_process_rtu_request(&slave, valid, sizeof(valid)) == 0 &&
                   g_read_count == 1U && g_tx_count == 1U &&
                   slave.length == 0U,
               "RTU slave recovers immediately after every ADU boundary");
    }

    PASS("rtu_adu_length_boundaries");
    return true;
}

static const test_t tests[] = {
    {"transport_reinitialization", test_transport_reinitialization},
    {"exact_tail_buffer_commits", test_exact_tail_buffer_commits},
    {"tcp_completion_with_fatal_tail", test_tcp_completion_with_fatal_tail},
    {"rtu_unit_id_domain", test_rtu_unit_id_domain},
    {"rtu_adu_length_boundaries", test_rtu_adu_length_boundaries},
    {"registry_ownership", test_registry_ownership},
    {"rtu_master_broadcast_semantics", test_rtu_master_broadcast_semantics},
    {"rtu_slave_broadcast_domains", test_rtu_slave_broadcast_domains},
    {"multi_write_scalar_quantity_domains",
     test_multi_write_scalar_quantity_domains},
    {"fc17_scalar_quantity_domains", test_fc17_scalar_quantity_domains},
    {"master_coil_padding_domains", test_master_coil_padding_domains},
    {"slave_coil_padding_domains", test_slave_coil_padding_domains},
};

/// @brief 运行所有 Modbus 回归 SIL 用例。
/// @return 全部测试通过时返回 0，否则返回 1。
int main(void)
{
    uint32_t pass = 0U;
    uint32_t fail = 0U;
    const uint32_t total = (uint32_t)(sizeof(tests) / sizeof(tests[0]));

    printf("=== modbus regression SIL Tests ===\n");
    for (uint32_t i = 0U; i < total; i++)
    {
        printf("  [%lu/%lu] %s ... ", (unsigned long)(i + 1U),
               (unsigned long)total, tests[i].name);
        fflush(stdout);
        if (tests[i].fn())
        {
            pass++;
        }
        else
        {
            fail++;
        }
    }
    printf("\n=== %lu/%lu passed", (unsigned long)pass,
           (unsigned long)total);
    if (fail > 0U)
    {
        printf(", %lu FAILED", (unsigned long)fail);
    }
    printf(" ===\n");
    return (fail > 0U) ? 1 : 0;
}
