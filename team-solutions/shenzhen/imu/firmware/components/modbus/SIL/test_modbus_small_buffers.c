/// @file  test_modbus_small_buffers.c
/// @brief Modbus RTU 与 TCP 最小缓冲区边界测试。

#include <stdio.h>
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

typedef bool (*test_fn)(void);

struct test_case
{
    const char *name;
    test_fn function;
};

static uint8_t g_tx[MODBUS_TCP_BUFFER_SIZE];
static uint32_t g_tx_length;
static uint32_t g_tx_count;
static uint32_t g_read_count;
static uint16_t g_last_read_addr;
static uint32_t g_write_count;
static struct modbus_message g_last_write;
static bool g_last_write_valid;
static uint32_t g_completion_count;
static error_t g_completion_error;
static bool g_completion_had_active_request;
static uint32_t g_completion_buffered_length;
static uint32_t g_disconnect_count;
static error_t g_disconnect_error;
static bool g_disconnect_observed_stopped;

/// @brief 复位全部外部可观测的回调状态。
static void _reset_observations(void)
{
    (void)memset(g_tx, 0, sizeof(g_tx));
    g_tx_length = 0U;
    g_tx_count = 0U;
    g_read_count = 0U;
    g_last_read_addr = 0U;
    g_write_count = 0U;
    (void)memset(&g_last_write, 0, sizeof(g_last_write));
    g_last_write_valid = false;
    g_completion_count = 0U;
    g_completion_error = ENODEV;
    g_completion_had_active_request = true;
    g_completion_buffered_length = UINT32_MAX;
    g_disconnect_count = 0U;
    g_disconnect_error = 0;
    g_disconnect_observed_stopped = false;
}

/// @brief 捕获一次同步的传输发送。
/// @param data [in] 调用期内的帧字节。
/// @param length [in] 帧长度，单位字节。
static void _on_send(const void *data, uint32_t length)
{
    g_tx_count++;
    g_tx_length = length;
    if (length <= sizeof(g_tx))
    {
        (void)memcpy(g_tx, data, length);
    }
}

/// @brief 统计一次读操作并提供确定性数据。
/// @param message [in,out] 接收数值的调用期读消息。
/// @return 记录该次读操作后返回 0。
static modbus_exception_t _on_read(struct modbus_message *message)
{
    g_read_count++;
    g_last_read_addr = message->addr;
    message->data = (uint16_t)(message->addr + 1U);
    return 0;
}

/// @brief 统计一次被接受的写操作。
/// @param message [in] 调用期写消息。
/// @return 记录该次写操作后返回 0。
static modbus_exception_t _on_write(const struct modbus_message *message)
{
    g_write_count++;
    g_last_write = *message;
    g_last_write_valid = true;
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
    g_completion_buffered_length = self->length;
}

/// @brief 记录一次 TCP 主站完成。
/// @param self [in] 其请求已完成的主站。
/// @param error [in] 终态事务结果。
static void _on_tcp_completion(modbus_tcp_master_t self, error_t error)
{
    g_completion_count++;
    g_completion_error = error;
    g_completion_had_active_request = self->has_execute;
    g_completion_buffered_length = self->rx_length;
}

/// @brief 记录一次致命的 TCP 主站流错误。
/// @param self [in] 已置于停止状态的主站。
/// @param error [in] 致命的流错误。
static void _on_master_disconnect(modbus_tcp_master_t self, error_t error)
{
    g_disconnect_count++;
    g_disconnect_error = error;
    g_disconnect_observed_stopped = self->stopped;
    g_tx_length = self->rx_length;
}

/// @brief 记录一次致命的 TCP 从站流错误。
/// @param self [in] 已置于停止状态的从站。
/// @param error [in] 致命的流错误。
static void _on_slave_disconnect(modbus_tcp_slave_t self, error_t error)
{
    g_disconnect_count++;
    g_disconnect_error = error;
    g_disconnect_observed_stopped = self->stopped;
    g_tx_length = self->rx_length;
}

/// @brief 由一个 PDU 构建完整的 TCP ADU。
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

/// @brief 按配置的帧间隔处理一个完整的 RTU 请求。
/// @param self [in,out] 接收请求的从站。
/// @param frame [in] 本次调用借用的完整帧。
/// @param length [in] 帧长度，单位字节。
/// @return 成功返回 0，否则返回接收/步进错误。
static error_t _process_rtu_request(modbus_rtu_slave_t self,
                                    const uint8_t *frame,
                                    uint32_t length)
{
    error_t result = modbus_rtu_slave_on_recv(self, frame, length);

    if (result != 0)
    {
        return result;
    }
    return modbus_rtu_slave_on_step(self, 1U);
}

/// @brief 校验 RTU 主站遵守八字节缓冲区限制。
/// @return 当所有最小缓冲区主站断言都通过时返回 true。
static bool test_rtu_master_minimum_buffer(void)
{
    struct
    {
        struct modbus_rtu_master master;
        uint16_t value;
    } fixture = {0};
    const struct modbus_rtu_master_config config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_completion = _on_rtu_completion,
    };
    struct modbus_execute execute = {
        .id = 0U,
        .cmd = MODBUS_WRITE_SINGLE_REG,
        .timeout = 10U,
        .addr = 2U,
        .len = 1U,
        .data = &fixture.value,
        .read_addr = 0U,
        .read_len = 0U,
        .read_data = NULL,
        .write_addr = 0U,
        .write_len = 0U,
        .write_data = NULL,
    };

    fixture.value = 0x1234U;
    ASSERT(MODBUS_RTU_BUFFER_SIZE == 8U,
           "suite requires the minimum RTU buffer");
    ASSERT(modbus_rtu_master_init(&fixture.master, &config) == 0,
           "initialize minimum-buffer RTU master");
    _reset_observations();
    ASSERT(modbus_rtu_master_execution(&fixture.master, &execute) == 0 &&
               g_tx_count == 1U && g_tx_length == 8U &&
               g_completion_count == 1U && g_completion_error == 0 &&
               !g_completion_had_active_request &&
               g_completion_buffered_length == 0U,
           "fixed RTU broadcast fits and completes");

    execute.id = 1U;
    execute.cmd = MODBUS_READ_REGS;
    execute.len = 2U;
    _reset_observations();
    ASSERT(modbus_rtu_master_execution(&fixture.master, &execute) == EINVAL &&
               g_tx_count == 0U && !fixture.master.has_execute,
           "RTU response larger than the buffer is rejected before send");

    execute.cmd = MODBUS_WRITE_MUL_COILS;
    execute.len = 1U;
    ASSERT(modbus_rtu_master_execution(&fixture.master, &execute) == EINVAL &&
               g_tx_count == 0U && !fixture.master.has_execute,
           "RTU request larger than the buffer is rejected before send");
    return true;
}

/// @brief 校验 RTU 从站的响应可容纳在八字节之内。
/// @return 当所有最小缓冲区从站断言都通过时返回 true。
static bool test_rtu_slave_minimum_buffer(void)
{
    struct
    {
        struct modbus_rtu_slave slave;
        struct modbus_slave node;
        union
        {
            struct modbus_rtu_read_request_wire read;
            struct modbus_rtu_write_single_wire write;
            uint8_t bytes[9];
        } request;
    } fixture = {0};
    const struct modbus_rtu_slave_config config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_read = _on_read,
        .on_write = _on_write,
    };

    ASSERT(modbus_rtu_slave_init(&fixture.slave, &config) == 0 &&
               modbus_slave_node_init(&fixture.node, 1U, _on_read,
                                      _on_write) == 0 &&
               modbus_rtu_slave_add_node(&fixture.slave, &fixture.node) == 0,
           "initialize minimum-buffer RTU slave");

    fixture.request.write = (struct modbus_rtu_write_single_wire){
        .id = 0U,
        .cmd = MODBUS_WRITE_SINGLE_REG,
        .addr = CPU_TO_BE16(2U),
        .data = CPU_TO_BE16(0x1234U),
        .crc = 0U,
    };
    fixture.request.write.crc = CPU_TO_LE16(
        modbus_crc(fixture.request.bytes, 6U));
    _reset_observations();
    ASSERT(_process_rtu_request(&fixture.slave, fixture.request.bytes, 8U) == 0 &&
               g_write_count == 1U && g_tx_count == 0U,
           "fixed RTU broadcast fits without a response");

    fixture.request.read = (struct modbus_rtu_read_request_wire){
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .addr = CPU_TO_BE16(0U),
        .len = CPU_TO_BE16(2U),
        .crc = 0U,
    };
    fixture.request.read.crc = CPU_TO_LE16(
        modbus_crc(fixture.request.bytes, 6U));
    _reset_observations();
    ASSERT(_process_rtu_request(&fixture.slave, fixture.request.bytes, 8U) == 0 &&
               g_read_count == 0U && g_tx_count == 1U &&
               g_tx_length == 5U &&
               U8_GET_FIELD(g_tx[1], 0U, 1U) == 1U &&
               g_tx[2] == MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE,
           "oversized RTU response becomes an in-buffer exception");

    _reset_observations();
    ASSERT(modbus_rtu_slave_on_recv(&fixture.slave, fixture.request.bytes,
                                    sizeof(fixture.request.bytes)) == EINVAL &&
               fixture.slave.length == 0U && g_tx_count == 0U,
           "oversized RTU input resets without callbacks");
    fixture.request.write = (struct modbus_rtu_write_single_wire){
        .id = 0U,
        .cmd = MODBUS_WRITE_SINGLE_REG,
        .addr = CPU_TO_BE16(2U),
        .data = CPU_TO_BE16(0x1234U),
        .crc = 0U,
    };
    fixture.request.write.crc = CPU_TO_LE16(
        modbus_crc(fixture.request.bytes, 6U));
    ASSERT(_process_rtu_request(&fixture.slave, fixture.request.bytes, 8U) == 0 &&
               g_write_count == 1U,
           "RTU slave recovers immediately after overflow");
    return true;
}

/// @brief 校验 TCP 主站遵守十二字节缓冲区限制。
/// @return 当所有最小缓冲区 TCP 主站断言都通过时返回 true。
static bool test_tcp_master_minimum_buffer(void)
{
    union modbus_tcp_buffer direct_buffer = {0};
    const uint8_t oversized_direct_pdu[6] = {0};
    struct
    {
        struct modbus_tcp_master master;
        uint16_t value;
        uint8_t response[MODBUS_TCP_BUFFER_SIZE];
    } fixture = {0};
    const struct modbus_tcp_master_config config = {
        .interval = 0U,
        .on_send = _on_send,
        .on_completion = _on_tcp_completion,
        .on_disconnect = _on_master_disconnect,
    };
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = MODBUS_WRITE_SINGLE_REG,
        .timeout = 10U,
        .addr = 2U,
        .len = 1U,
        .data = &fixture.value,
        .read_addr = 0U,
        .read_len = 0U,
        .read_data = NULL,
        .write_addr = 0U,
        .write_len = 0U,
        .write_data = NULL,
    };

    fixture.value = 0x1234U;
    ASSERT(MODBUS_TCP_BUFFER_SIZE == 12U,
           "suite requires the minimum TCP buffer");
    _reset_observations();
    ASSERT(modbus_tcp_send(_on_send, &direct_buffer, 1U, 1U,
                           oversized_direct_pdu,
                           sizeof(oversized_direct_pdu)) == EMSGSIZE &&
               g_tx_count == 0U,
           "common TCP sender rejects a PDU larger than its union");
    ASSERT(modbus_tcp_master_init(&fixture.master, &config) == 0,
           "initialize minimum-buffer TCP master");
    _reset_observations();
    ASSERT(modbus_tcp_master_execution(&fixture.master, &execute) == 0 &&
               g_tx_count == 1U && g_tx_length == 12U,
           "fixed TCP request fits the buffer");
    (void)memcpy(fixture.response, g_tx, sizeof(fixture.response));
    ASSERT(modbus_tcp_master_on_recv(&fixture.master, fixture.response,
                                     sizeof(fixture.response)) == 0 &&
               g_tx_length == 12U && g_completion_count == 1U &&
               g_completion_error == 0 &&
               !g_completion_had_active_request &&
               g_completion_buffered_length == 0U,
           "fixed TCP response completes from the minimum buffer");

    execute.cmd = MODBUS_READ_REGS;
    execute.len = 2U;
    _reset_observations();
    ASSERT(modbus_tcp_master_execution(&fixture.master, &execute) == EINVAL &&
               g_tx_count == 0U && !fixture.master.has_execute,
           "TCP response larger than the buffer is rejected before send");

    execute.cmd = MODBUS_WRITE_MUL_COILS;
    execute.len = 1U;
    ASSERT(modbus_tcp_master_execution(&fixture.master, &execute) == EINVAL &&
               g_tx_count == 0U && !fixture.master.has_execute,
           "TCP request larger than the buffer is rejected before send");
    return true;
}

/// @brief 校验 TCP 从站的响应可容纳在十二字节之内。
/// @return 当所有最小缓冲区 TCP 从站断言都通过时返回 true。
static bool test_tcp_slave_minimum_buffer(void)
{
    struct
    {
        struct modbus_tcp_slave slave;
        struct modbus_slave node;
        uint8_t request[MODBUS_TCP_BUFFER_SIZE + 2U];
    } fixture = {0};
    const struct modbus_tcp_slave_config config = {
        .on_send = _on_send,
        .on_disconnect = _on_slave_disconnect,
    };
    const uint8_t fixed_pdu[5] = {
        MODBUS_WRITE_SINGLE_REG, 0U, 2U, 0x12U, 0x34U};
    const uint8_t read_pdu[5] = {
        MODBUS_READ_REGS, 0U, 0U, 0U, 2U};
    const uint8_t oversized_pdu[7] = {
        MODBUS_WRITE_MUL_COILS, 0U, 0U, 0U, 1U, 1U, 1U};

    ASSERT(modbus_tcp_slave_init(&fixture.slave, &config) == 0 &&
               modbus_slave_node_init(&fixture.node, 1U, _on_read,
                                      _on_write) == 0 &&
               modbus_tcp_slave_add_node(&fixture.slave, &fixture.node) == 0,
           "initialize minimum-buffer TCP slave");

    (void)_build_tcp_adu(fixture.request, 1U, 1U, fixed_pdu,
                         sizeof(fixed_pdu));
    _reset_observations();
    ASSERT(modbus_tcp_slave_on_recv(&fixture.slave, fixture.request, 12U) ==
                   0 &&
               g_write_count == 1U && g_tx_count == 1U &&
               g_tx_length == 12U,
           "fixed TCP request and response fit the minimum buffer");

    (void)_build_tcp_adu(fixture.request, 2U, 1U, read_pdu,
                         sizeof(read_pdu));
    _reset_observations();
    ASSERT(modbus_tcp_slave_on_recv(&fixture.slave, fixture.request, 12U) ==
                   0 &&
               g_read_count == 0U && g_tx_count == 1U &&
               g_tx_length == 9U &&
               U8_GET_FIELD(g_tx[MODBUS_TCP_MBAP_SIZE], 0U, 1U) == 1U &&
               g_tx[MODBUS_TCP_MBAP_SIZE + 1U] ==
                   MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE,
           "oversized TCP response becomes an in-buffer exception");

    (void)_build_tcp_adu(fixture.request, 3U, 1U, oversized_pdu,
                         sizeof(oversized_pdu));
    _reset_observations();
    ASSERT(modbus_tcp_slave_on_recv(&fixture.slave, fixture.request,
                                    sizeof(fixture.request)) == EMSGSIZE &&
               fixture.slave.stopped && fixture.slave.rx_length == 0U &&
               g_write_count == 0U && g_tx_count == 0U &&
               g_disconnect_count == 1U &&
               g_disconnect_error == EMSGSIZE,
           "oversized TCP request stops the connection without callbacks");
    (void)_build_tcp_adu(fixture.request, 4U, 1U, fixed_pdu,
                         sizeof(fixed_pdu));
    ASSERT(modbus_tcp_slave_on_recv(&fixture.slave, fixture.request, 12U) ==
                   ENODEV &&
               modbus_tcp_slave_init(&fixture.slave, &config) == 0 &&
               modbus_slave_node_init(&fixture.node, 1U, _on_read,
                                      _on_write) == 0 &&
               modbus_tcp_slave_add_node(&fixture.slave, &fixture.node) == 0 &&
               modbus_tcp_slave_on_recv(&fixture.slave, fixture.request, 12U) ==
                   0 &&
               g_write_count == 1U && g_tx_count == 1U,
           "TCP slave recovers after socket reconnection and initialization");
    return true;
}

static const struct test_case tests[] = {
    {"rtu_master_minimum_buffer", test_rtu_master_minimum_buffer},
    {"rtu_slave_minimum_buffer", test_rtu_slave_minimum_buffer},
    {"tcp_master_minimum_buffer", test_tcp_master_minimum_buffer},
    {"tcp_slave_minimum_buffer", test_tcp_slave_minimum_buffer},
};

/// @brief 运行所有最小缓冲区 SIL 用例。
/// @return 全部测试通过时返回 0，否则返回 1。
int main(void)
{
    uint32_t passed = 0U;
    const uint32_t total = (uint32_t)(sizeof(tests) / sizeof(tests[0]));

    printf("=== modbus minimum-buffer SIL tests ===\n");
    for (uint32_t index = 0U; index < total; index++)
    {
        printf("  [%lu/%lu] %s ... ", (unsigned long)(index + 1U),
               (unsigned long)total, tests[index].name);
        if (tests[index].function())
        {
            passed++;
            printf("PASS\n");
        }
    }
    printf("=== %lu/%lu passed ===\n", (unsigned long)passed,
           (unsigned long)total);
    return (passed == total) ? 0 : 1;
}
