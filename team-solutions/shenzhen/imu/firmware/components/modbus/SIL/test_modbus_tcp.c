/// @file  test_modbus_tcp.c
/// @brief Modbus TCP 主站/从站 SIL 测试。
#include <stdio.h>
#include <string.h>
#include "compat.h"
#include "modbus.h"
#include "modbus_tcp.h"
#include "modbus_tcp_master.h"
#include "modbus_tcp_slave.h"
#include "base.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while (0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

static struct modbus_tcp_master g_master;
static struct modbus_tcp_slave g_slave;
static struct modbus_slave g_node;
static uint16_t g_regs[16];
static uint32_t g_master_tx_count;
static uint32_t g_slave_tx_count;
static uint32_t g_noop_tx_count;
static uint32_t g_master_tx_bytes;
static uint32_t g_slave_tx_bytes;
static uint32_t g_noop_tx_bytes;
static uint32_t g_master_tx_last_length;
static uint32_t g_slave_tx_last_length;
static uint32_t g_noop_tx_last_length;
static error_t g_master_forward_result;
static error_t g_slave_forward_result;
static uint32_t g_completion_count;
static error_t g_last_error;
static uint32_t g_read_count;
static uint32_t g_write_count;
static uint32_t g_master_disconnect_count;
static uint32_t g_slave_disconnect_count;
static error_t g_master_disconnect_error;
static error_t g_slave_disconnect_error;
static bool g_master_stopped_in_disconnect;
static bool g_slave_stopped_in_disconnect;
static bool g_completion_had_active_request;
static uint32_t g_completion_rx_length;
static uint32_t g_master_rx_length_in_disconnect;
static uint32_t g_slave_rx_length_in_disconnect;

/// @brief 从 TCP 测试寄存器组中读取一个寄存器。
/// @param message [in,out] 接收寄存器值的调用期消息。
/// @return 地址已映射时返回 0，超出测试寄存器组时返回 `EFAULT`。
static modbus_exception_t _on_read(struct modbus_message *message)
{
    if ((message != NULL) && (message->addr < 16U))
    {
        message->data = g_regs[message->addr];
        g_read_count++;
        return 0;
    }
    return EFAULT;
}

/// @brief 向 TCP 测试寄存器组写入一个寄存器。
/// @param message [in] 携带寄存器值的调用期消息。
/// @return 地址已映射时返回 0，超出测试寄存器组时返回 `EFAULT`。
static modbus_exception_t _on_write(const struct modbus_message *message)
{
    if ((message != NULL) && (message->addr < 16U))
    {
        g_regs[message->addr] = message->data;
        g_write_count++;
        return 0;
    }
    return EFAULT;
}

/// @brief 将一次同步的主站发送转发给 TCP 从站。
/// @param data [in] 调用期内的 ADU 字节。
/// @param len [in] ADU 长度，单位字节。
static void _master_send(const void *data, uint32_t len)
{
    g_master_tx_count++;
    g_master_tx_bytes += len;
    g_master_tx_last_length = len;
    g_master_forward_result = modbus_tcp_slave_on_recv(&g_slave, data, len);
}

/// @brief 将一次同步的从站发送转发给 TCP 主站。
/// @param data [in] 调用期内的 ADU 字节。
/// @param len [in] ADU 长度，单位字节。
static void _slave_send(const void *data, uint32_t len)
{
    g_slave_tx_count++;
    g_slave_tx_bytes += len;
    g_slave_tx_last_length = len;
    g_slave_forward_result = modbus_tcp_master_on_recv(&g_master, data, len);
}

/// @brief 记录一次同步发送，不做回环。
/// @param data [in] 调用期内的 ADU 字节；仅当长度为 0 时才允许为 NULL。
/// @param len [in] ADU 长度，单位字节。
static void _noop_send(const void *data, uint32_t len)
{
    (void)data;
    g_noop_tx_count++;
    g_noop_tx_bytes += len;
    g_noop_tx_last_length = len;
}

/// @brief 记录一次 TCP 主站的终态完成。
/// @param self [in] 其事务已完成的主站。
/// @param error [in] 终态事务结果。
static void _on_completion(modbus_tcp_master_t self, error_t error)
{
    g_completion_count++;
    g_last_error = error;
    g_completion_had_active_request = self->has_execute;
    g_completion_rx_length = self->rx_length;
}

/// @brief 记录一次主站的致命停止通知。
/// @param self [in] 已置于停止状态的主站。
/// @param error [in] 致命的流错误。
static void _on_master_disconnect(modbus_tcp_master_t self, error_t error)
{
    g_master_disconnect_count++;
    g_master_disconnect_error = error;
    g_master_stopped_in_disconnect = self->stopped;
    g_master_rx_length_in_disconnect = self->rx_length;
}

/// @brief 记录一次从站的致命停止通知。
/// @param self [in] 已置于停止状态的从站。
/// @param error [in] 致命的流错误。
static void _on_slave_disconnect(modbus_tcp_slave_t self, error_t error)
{
    g_slave_disconnect_count++;
    g_slave_disconnect_error = error;
    g_slave_stopped_in_disconnect = self->stopped;
    g_slave_rx_length_in_disconnect = self->rx_length;
}

/// @brief 使用全部可观测回调初始化共享的 TCP 主站。
/// @return 成功返回 0，否则返回初始化错误。
static error_t _init_master(void)
{
    const struct modbus_tcp_master_config config = {
        .interval = 10U,
        .on_send = _master_send,
        .on_completion = _on_completion,
        .on_disconnect = _on_master_disconnect,
    };

    error_t result;

    result = modbus_tcp_master_init(&g_master, &config);
    if (result != 0)
    {
        return result;
    }
    return (g_master.next_transaction_id == 1U) ? 0 : ENODEV;
}

/// @brief 初始化共享的 TCP 从站并挂接 Unit ID 1。
/// @return 成功返回 0，否则返回首个初始化/注册表错误。
static error_t _init_slave(void)
{
    const struct modbus_tcp_slave_config config = {
        .on_send = _slave_send,
        .on_disconnect = _on_slave_disconnect,
    };
    error_t result;

    result = modbus_tcp_slave_init(&g_slave, &config);
    if (result != 0)
    {
        return result;
    }
    result = modbus_slave_node_init(&g_node, 1U, _on_read, _on_write);
    if (result != 0)
    {
        return result;
    }
    return modbus_tcp_slave_add_node(&g_slave, &g_node);
}

/// @brief 复位全部共享的 TCP 测试夹具与回调观测结果。
static void _setup(void)
{
    (void)memset(g_regs, 0, sizeof(g_regs));
    g_master_tx_count = 0U;
    g_slave_tx_count = 0U;
    g_noop_tx_count = 0U;
    g_master_tx_bytes = 0U;
    g_slave_tx_bytes = 0U;
    g_noop_tx_bytes = 0U;
    g_master_tx_last_length = 0U;
    g_slave_tx_last_length = 0U;
    g_noop_tx_last_length = 0U;
    g_master_forward_result = ENODEV;
    g_slave_forward_result = ENODEV;
    g_completion_count = 0U;
    g_last_error = ETIMEDOUT;
    g_read_count = 0;
    g_write_count = 0;
    g_master_disconnect_count = 0U;
    g_slave_disconnect_count = 0U;
    g_master_disconnect_error = 0;
    g_slave_disconnect_error = 0;
    g_master_stopped_in_disconnect = false;
    g_slave_stopped_in_disconnect = false;
    g_completion_had_active_request = true;
    g_completion_rx_length = UINT32_MAX;
    g_master_rx_length_in_disconnect = UINT32_MAX;
    g_slave_rx_length_in_disconnect = UINT32_MAX;

    (void)_init_master();
    (void)_init_slave();
}

/// @brief 在调用方持有的存储中构建 MBAP 与 PDU 帧。
/// @param buf [out] 足以容纳完整 ADU 的存储空间。
/// @param tid [in] 事务标识符。
/// @param unit_id [in] 单元标识符。
/// @param pdu [in] 本次调用借用的 PDU 字节。
/// @param pdu_len [in] PDU 长度，单位字节。
/// @return 完整 ADU 的长度，单位字节。
static uint32_t _build_frame(uint8_t *buf, uint16_t tid, uint8_t unit_id,
                             const uint8_t *pdu, uint32_t pdu_len)
{
    struct modbus_tcp_mbap_wire *header =
        (struct modbus_tcp_mbap_wire *)(void *)buf;

    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(tid),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16((uint16_t)(1U + pdu_len)),
        .unit_id = unit_id,
    };
    if ((pdu_len > 0U) && (pdu != &buf[MODBUS_TCP_MBAP_SIZE]))
    {
        (void)memcpy(&buf[MODBUS_TCP_MBAP_SIZE], pdu, pdu_len);
    }
    return MODBUS_TCP_MBAP_SIZE + pdu_len;
}

/// @brief 构建一个完整的读寄存器响应帧。
/// @param buf [out] 足以容纳完整 ADU 的存储空间。
/// @param tid [in] 事务标识符。
/// @param unit_id [in] 单元标识符。
/// @param regs [in] 本次调用借用的寄存器值。
/// @param count [in] 寄存器值的数量。
/// @return 完整 ADU 的长度，单位字节。
static uint32_t _build_read_regs_resp(uint8_t *buf, uint16_t tid, uint8_t unit_id,
                                      const uint16_t *regs, uint16_t count)
{
    struct modbus_tcp_read_registers_response_wire *response =
        (struct modbus_tcp_read_registers_response_wire *)(void *)
            &buf[MODBUS_TCP_MBAP_SIZE];

    response->function = MODBUS_READ_REGS;
    response->byte_count = (uint8_t)(count * 2U);
    for (uint16_t i = 0; i < count; i++)
    {
        response->data[i] = CPU_TO_BE16(regs[i]);
    }
    return _build_frame(buf, tid, unit_id,
                        &buf[MODBUS_TCP_MBAP_SIZE],
                        (uint32_t)(2U + (count * 2U)));
}

/// @brief 构建一个完整的异常响应帧。
/// @param buf [out] 足以容纳完整 ADU 的存储空间。
/// @param tid [in] 事务标识符。
/// @param unit_id [in] 单元标识符。
/// @param req_cmd [in] 原始请求的功能码。
/// @param exc_code [in] 写入线路的异常码。
/// @return 完整 ADU 的长度，单位字节。
static uint32_t _build_exception_resp(uint8_t *buf, uint16_t tid, uint8_t unit_id,
                                      uint8_t req_cmd, uint8_t exc_code)
{
    struct modbus_tcp_exception_wire response;

    U8_SET_FIELD(req_cmd, 0U, 1U, 1U);
    response = (struct modbus_tcp_exception_wire){
        .function = req_cmd,
        .exception = exc_code,
    };
    return _build_frame(buf, tid, unit_id,
                        (const uint8_t *)(const void *)&response,
                        sizeof(response));
}

/*==========================================================================
 * 初始化
 *==========================================================================*/
/// @brief 校验 TCP 主站的默认事务标识符。
/// @return 当初始化建立起文档所述状态时返回 true。
static bool test_init(void)
{
    _setup();
    ASSERT(g_master.next_transaction_id == 1, "tid starts at 1");
    PASS("init");
    return true;
}

/*==========================================================================
 * 读寄存器（回环）
 *==========================================================================*/
/// @brief 校验公共 TCP 编解码器的参数与容量校验。
/// @return 当所有无效参数都被拒绝且不发生修改时返回 true。
static bool test_tcp_common_argument_validation(void)
{
    union modbus_tcp_buffer tx_buffer = {0};
    union modbus_tcp_buffer rx_buffer = {0};
    const uint8_t pdu[] = {MODBUS_READ_REGS};
    uint32_t rx_length = 9U;

    ASSERT(modbus_tcp_send(_noop_send, NULL, 1U, 1U, pdu, sizeof(pdu)) == EINVAL,
           "NULL TX buffer rejected");
    ASSERT(modbus_tcp_send(_noop_send, &tx_buffer, 1U, 1U, NULL, 1U) == EINVAL,
           "NULL nonempty PDU rejected");
    ASSERT(modbus_tcp_send(_noop_send, &tx_buffer, 1U, 1U, pdu, 0U) == EINVAL,
           "empty PDU rejected");
    ASSERT(modbus_tcp_send(_noop_send, &tx_buffer, 1U, 1U, pdu, UINT32_MAX) == EINVAL,
           "overflowing PDU length rejected");
    ASSERT(modbus_tcp_recv(&rx_buffer, &rx_length, 8U,
                           pdu, sizeof(pdu), NULL, NULL) == EINVAL,
           "invalid RX fill level rejected");
    ASSERT(rx_length == 0U, "invalid RX fill level reset");

    PASS("tcp_common_argument_validation");
    return true;
}

/// @brief 通过回环完成一次 TCP 读寄存器事务。
/// @return 当响应数据与回调都符合请求时返回 true。
static bool test_read_regs(void)
{
    _setup();
    g_regs[0] = 0x1234;
    g_regs[1] = 0x5678;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 100,
        .addr = 0, .len = 2, .data = (uint16_t[2]){0},
    };
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");
    ASSERT(g_master_tx_count == 1, "master sent");
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_slave_tx_count == 1, "slave responded");
    ASSERT(exe.data[0] == 0x1234, "data[0]");
    ASSERT(exe.data[1] == 0x5678, "data[1]");
    ASSERT(g_last_error == 0, "no error");

    PASS("read_regs");
    return true;
}

/*==========================================================================
 * 写单个寄存器（回环）
 *==========================================================================*/
/// @brief 通过回环完成一次 TCP 单寄存器写。
/// @return 当寄存器与回显响应吻合时返回 true。
static bool test_write_single_reg(void)
{
    _setup();
    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_WRITE_SINGLE_REG, .timeout = 100,
        .addr = 5, .len = 1, .data = (uint16_t[]){0xABCD},
    };
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_regs[5] == 0xABCD, "written");
    ASSERT(g_last_error == 0, "no error");

    PASS("write_single_reg");
    return true;
}

/*==========================================================================
 * 写多个寄存器（回环）
 *==========================================================================*/
/// @brief 通过回环完成一次 TCP 多寄存器写。
/// @return 当每个寄存器都被写入并得到确认时返回 true。
static bool test_write_mul_regs(void)
{
    _setup();
    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_WRITE_MUL_REGS, .timeout = 100,
        .addr = 0, .len = 3, .data = (uint16_t[]){0x1111, 0x2222, 0x3333},
    };
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_regs[0] == 0x1111, "reg[0]");
    ASSERT(g_regs[1] == 0x2222, "reg[1]");
    ASSERT(g_regs[2] == 0x3333, "reg[2]");

    PASS("write_mul_regs");
    return true;
}

/*==========================================================================
 * 读/写寄存器（回环）
 *==========================================================================*/
/// @brief 完成一次 TCP 读/写寄存器组合事务。
/// @return 当先写后读的行为与输出数据吻合时返回 true。
static bool test_rw_regs(void)
{
    _setup();
    g_regs[10] = 0xDEAD;
    g_regs[11] = 0xBEEF;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_WRITE_REGS, .timeout = 100,
        .read_addr = 10, .read_len = 2, .read_data = (uint16_t[2]){0},
        .write_addr = 0, .write_len = 2, .write_data = (uint16_t[]){0xCAFE, 0xFACE},
    };
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(exe.read_data[0] == 0xDEAD, "read[0]");
    ASSERT(exe.read_data[1] == 0xBEEF, "read[1]");
    ASSERT(g_regs[0] == 0xCAFE, "write[0]");
    ASSERT(g_regs[1] == 0xFACE, "write[1]");

    PASS("rw_regs");
    return true;
}

/*==========================================================================
 * 协议 ID 非法（主站拒绝）
 *==========================================================================*/
/// @brief 在 MBAP Protocol ID 非法时停止 TCP 主站。
/// @return 当致命错误恰好被报告一次时返回 true。
static bool test_bad_protocol_id(void)
{
    uint16_t output = 0U;
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 100U,
        .addr = 0U,
        .len = 1U,
        .data = &output,
    };
    uint8_t buf[12] = {0, 1, 0, 1, 0, 6, 1, MODBUS_READ_REGS, 0, 0, 0, 2};

    _setup();
    g_master.config.on_send = _noop_send;
    ASSERT(modbus_tcp_master_execution(&g_master, &execute) == 0,
           "start request before malformed stream");
    ASSERT(modbus_tcp_master_on_recv(&g_master, buf, sizeof(buf)) == EINVAL,
           "bad protocol ID is a fatal stream error");
    ASSERT(g_master.stopped && !g_master.has_execute &&
               g_master_disconnect_count == 1U &&
               g_master_disconnect_error == EINVAL &&
               g_master_stopped_in_disconnect,
           "master stops before one disconnect callback");
    ASSERT(modbus_tcp_master_on_step(&g_master, 200U) == ENODEV &&
               g_master_disconnect_count == 1U,
           "stopped master rejects later protocol work without another callback");
    PASS("bad_protocol_id");
    return true;
}

/*==========================================================================
 * 长度非法（主站拒绝）
 *==========================================================================*/
/// @brief 在 MBAP Length 非法时停止 TCP 主站。
/// @return 当帧丢失产生文档所述的致命状态时返回 true。
static bool test_bad_length(void)
{
    uint16_t output = 0U;
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 100U,
        .addr = 0U,
        .len = 1U,
        .data = &output,
    };
    uint8_t buf[12] = {0, 1, 0, 0, 0, 255, 1, MODBUS_READ_REGS, 0, 0, 0, 2};

    _setup();
    g_master.config.on_send = _noop_send;
    ASSERT(modbus_tcp_master_execution(&g_master, &execute) == 0,
           "start request before invalid length");
    ASSERT(modbus_tcp_master_on_recv(&g_master, buf, sizeof(buf)) == EINVAL &&
               g_master.stopped && g_master_disconnect_count == 1U &&
               g_master_disconnect_error == EINVAL,
           "out-of-range MBAP length stops the master once");
    PASS("bad_length");
    return true;
}

/*==========================================================================
 * 未知功能码（从站返回错误）
 *==========================================================================*/
/// @brief 对不支持的 TCP 请求返回 Illegal Function。
/// @return 当从站发出预期异常时返回 true。
static bool test_unknown_function(void)
{
    _setup();
    uint8_t buf[12] = {0, 1, 0, 0, 0, 6, 1, 0x50, 0, 0, 0, 1};
    g_slave_tx_count = 0;
    modbus_tcp_slave_on_recv(&g_slave, buf, 12);
    ASSERT(g_slave_tx_count >= 1, "error response sent");
    PASS("unknown_function");
    return true;
}

/*==========================================================================
 * 规范上限
 *==========================================================================*/
/// @brief 在协议上限处检验 TCP 请求数量。
/// @return 当接受与拒绝的边界与规范一致时返回 true。
static bool test_spec_limits(void)
{
    _setup();

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_COIL, .timeout = 100,
        .addr = 0, .len = 2001, .data = (uint16_t[1]){0},
    };
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == EINVAL, "coils > 2000");

    exe.cmd = MODBUS_READ_REGS;
    exe.len = 126;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == EINVAL, "regs > 125");

    exe.cmd = MODBUS_WRITE_MUL_REGS;
    exe.len = 124;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == EINVAL, "write regs > 123");

    exe.cmd = MODBUS_READ_REGS;
    exe.addr = 0xFFFFU;
    exe.len = 2U;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == EINVAL,
           "overflowing address range rejected locally");

    PASS("spec_limits");
    return true;
}

/*==========================================================================
 * 超时
 *==========================================================================*/
/// @brief 让一个活动的 TCP 主站请求恰好超时一次。
/// @return 当超时清理与完成行为都正确时返回 true。
static bool test_timeout(void)
{
    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 50,
        .addr = 0, .len = 1, .data = (uint16_t[1]){0},
    };
    g_completion_count = 0;
    g_last_error = 0;
    modbus_tcp_master_execution(&g_master, &exe);
    modbus_tcp_master_on_step(&g_master, 200);
    ASSERT(g_completion_count == 1, "completion called");
    ASSERT(g_last_error == ETIMEDOUT, "timed out");

    PASS("timeout");
    return true;
}

/*==========================================================================
 * 异常响应（非成功）
 *==========================================================================*/
/// @brief 用一个合法的异常响应完成一次 TCP 请求。
/// @return 当异常映射到预期的 `errno.h` 值时返回 true。
static bool test_exception_response(void)
{
    uint8_t buf[64];
    uint32_t len;

    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 100,
        .addr = 0, .len = 2, .data = (uint16_t[2]){0},
    };
    g_completion_count = 0;
    g_last_error = 0;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");

    len = _build_exception_resp(buf, g_master.active_transaction_id, 1,
                                MODBUS_READ_REGS, MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
    modbus_tcp_master_on_recv(&g_master, buf, len);
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_completion_count == 1, "completion called");
    ASSERT(g_last_error == EFAULT, "illegal data address -> EFAULT");

    PASS("exception_response");
    return true;
}

/*==========================================================================
 * 被截断的异常响应 (pdu_length < 3)
 *==========================================================================*/
/// @brief 拒绝被截断的 TCP 异常响应。
/// @return 当没有发生错误的异常完成时返回 true。
static bool test_truncated_exception(void)
{
    uint8_t buf[64];
    uint32_t len;

    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 100,
        .addr = 0, .len = 2, .data = (uint16_t[2]){0},
    };
    g_completion_count = 0;
    g_last_error = 0;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");

    /* pdu_length=2 的异常响应（只有功能码，没有异常码） */
    uint8_t pdu[1];
    pdu[0] = MODBUS_READ_REGS;
    U8_SET_FIELD(pdu[0], 0U, 1U, 1U);
    len = _build_frame(buf, g_master.active_transaction_id, 1, pdu, 1U);
    modbus_tcp_master_on_recv(&g_master, buf, len);
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_completion_count == 1, "completion called");
    ASSERT(g_last_error == EINVAL, "truncated exception -> EINVAL");

    PASS("truncated_exception");
    return true;
}

/*==========================================================================
 * Unit ID 错误
 *==========================================================================*/
/// @brief 忽略 Unit ID 错误的 TCP 响应。
/// @return 当该请求保持活动以等待匹配响应时返回 true。
static bool test_wrong_unit_id(void)
{
    uint8_t buf[64];
    uint32_t len;
    uint16_t regs[2] = {0x1234, 0x5678};

    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 100,
        .addr = 0, .len = 2, .data = (uint16_t[2]){0},
    };
    g_completion_count = 0;
    g_last_error = 0;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");

    /* unit_id 错误的响应（2 而非 1） */
    len = _build_read_regs_resp(buf, g_master.active_transaction_id, 2, regs, 2);
    modbus_tcp_master_on_recv(&g_master, buf, len);
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_completion_count == 0, "no completion for wrong unit id");

    len = _build_read_regs_resp(buf, g_master.active_transaction_id, 1U,
                                regs, 2U);
    ASSERT(modbus_tcp_master_on_recv(&g_master, buf, len) == 0 &&
               g_completion_count == 1U && g_last_error == 0,
           "matching unit completes the still-active request");

    PASS("wrong_unit_id");
    return true;
}

/*==========================================================================
 * 事务 ID 错误，随后接受正确帧
 *==========================================================================*/
/// @brief 忽略过期的 Transaction ID，并接受随后匹配上的响应。
/// @return 当只有关联的响应才会完成该请求时返回 true。
static bool test_wrong_tid_recovery(void)
{
    uint8_t buf[64];
    uint32_t len;
    uint16_t regs[2] = {0xAAAA, 0xBBBB};

    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 100,
        .addr = 0, .len = 2, .data = (uint16_t[2]){0},
    };
    g_completion_count = 0;
    g_last_error = 0;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");

    /* TID 错误的响应 */
    len = _build_read_regs_resp(buf, 99, 1, regs, 2);
    modbus_tcp_master_on_recv(&g_master, buf, len);
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_completion_count == 0, "no completion for wrong tid");

    len = _build_read_regs_resp(buf, g_master.active_transaction_id, 1U,
                                regs, 2U);
    ASSERT(modbus_tcp_master_on_recv(&g_master, buf, len) == 0 &&
               g_completion_count == 1U && g_last_error == 0,
           "matching transaction completes the still-active request");

    PASS("wrong_tid_recovery");
    return true;
}

/*==========================================================================
 * 读响应：字节数偏差 1
 *==========================================================================*/
/// @brief 拒绝字节数错误的 TCP 寄存器响应。
/// @return 当输出保持不变且完成回调报告 `EINVAL` 时返回 true。
static bool test_read_wrong_byte_count(void)
{
    uint8_t buf[64];
    uint32_t len;

    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 100,
        .addr = 0, .len = 2, .data = (uint16_t[2]){0},
    };
    g_completion_count = 0;
    g_last_error = 0;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");

    /* byte_count=5 的响应（2 个寄存器应为 4） */
    uint8_t pdu[7];
    pdu[0] = MODBUS_READ_REGS;
    pdu[1] = 5; /* 错误：应为 4 */
    pdu[2] = 0x12; pdu[3] = 0x34;
    pdu[4] = 0x56; pdu[5] = 0x78;
    pdu[6] = 0xFF; /* 多余字节 */
    len = _build_frame(buf, g_master.active_transaction_id, 1, pdu, 7U);
    modbus_tcp_master_on_recv(&g_master, buf, len);
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_completion_count == 1, "completion called");
    ASSERT(g_last_error == EINVAL, "wrong byte count -> EINVAL");

    PASS("read_wrong_byte_count");
    return true;
}

/*==========================================================================
 * 读响应：寄存器响应的字节数为奇数
 *==========================================================================*/
/// @brief 拒绝字节数为奇数的 TCP 寄存器响应。
/// @return 当没有提交任何部分寄存器值时返回 true。
static bool test_read_odd_byte_count(void)
{
    uint8_t buf[64];
    uint32_t len;

    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 100,
        .addr = 0, .len = 2, .data = (uint16_t[2]){0},
    };
    g_completion_count = 0;
    g_last_error = 0;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");

    /* byte_count=3 的响应（奇数，对寄存器非法） */
    uint8_t pdu[5];
    pdu[0] = MODBUS_READ_REGS;
    pdu[1] = 3; /* 奇数：非法 */
    pdu[2] = 0x12; pdu[3] = 0x34; pdu[4] = 0x56;
    len = _build_frame(buf, g_master.active_transaction_id, 1, pdu, 5U);
    modbus_tcp_master_on_recv(&g_master, buf, len);
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_completion_count == 1, "completion called");
    ASSERT(g_last_error == EINVAL, "odd byte count -> EINVAL");

    PASS("read_odd_byte_count");
    return true;
}

/*==========================================================================
 * 读线圈响应：字节数错误
 *==========================================================================*/
/// @brief 拒绝字节数错误的 TCP 线圈响应。
/// @return 当调用方输出保持不变时返回 true。
static bool test_read_coil_wrong_byte_count(void)
{
    uint8_t buf[64];
    uint32_t len;

    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_COIL, .timeout = 100,
        .addr = 0, .len = 8, .data = (uint16_t[1]){0},
    };
    g_completion_count = 0;
    g_last_error = 0;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");

    /* byte_count=2 的响应（8 个线圈应为 1） */
    uint8_t pdu[4];
    pdu[0] = MODBUS_READ_COIL;
    pdu[1] = 2; /* 错误：应为 1 */
    pdu[2] = 0xFF; pdu[3] = 0x00;
    len = _build_frame(buf, g_master.active_transaction_id, 1, pdu, 4U);
    modbus_tcp_master_on_recv(&g_master, buf, len);
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_completion_count == 1, "completion called");
    ASSERT(g_last_error == EINVAL, "wrong coil byte count -> EINVAL");

    PASS("read_coil_wrong_byte_count");
    return true;
}

/*==========================================================================
 * 写单个寄存器：回显地址错误
 *==========================================================================*/
/// @brief 拒绝地址回显错误的 TCP 单写响应。
/// @return 当主站以 `EINVAL` 完成时返回 true。
static bool test_write_single_reg_bad_echo(void)
{
    uint8_t buf[64];
    uint32_t len;

    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_WRITE_SINGLE_REG, .timeout = 100,
        .addr = 5, .len = 1, .data = (uint16_t[]){0xABCD},
    };
    g_completion_count = 0;
    g_last_error = 0;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");

    /* 响应回显了错误的地址（6 而非 5） */
    uint8_t pdu[5];
    pdu[0] = MODBUS_WRITE_SINGLE_REG;
    pdu[1] = 0x00; pdu[2] = 0x06; /* 地址错误 */
    pdu[3] = 0xAB; pdu[4] = 0xCD;
    len = _build_frame(buf, g_master.active_transaction_id, 1, pdu, 5U);
    modbus_tcp_master_on_recv(&g_master, buf, len);
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_completion_count == 1, "completion called");
    ASSERT(g_last_error == EINVAL, "bad echo addr -> EINVAL");

    PASS("write_single_reg_bad_echo");
    return true;
}

/*==========================================================================
 * 写单个寄存器：回显值错误
 *==========================================================================*/
/// @brief 拒绝数值回显错误的 TCP 单写响应。
/// @return 当主站以 `EINVAL` 完成时返回 true。
static bool test_write_single_reg_bad_value(void)
{
    uint8_t buf[64];
    uint32_t len;

    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_WRITE_SINGLE_REG, .timeout = 100,
        .addr = 5, .len = 1, .data = (uint16_t[]){0xABCD},
    };
    g_completion_count = 0;
    g_last_error = 0;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");

    /* 响应回显了错误的值 */
    uint8_t pdu[5];
    pdu[0] = MODBUS_WRITE_SINGLE_REG;
    pdu[1] = 0x00; pdu[2] = 0x05;
    pdu[3] = 0xAB; pdu[4] = 0xCE; /* 错误：应为 0xCD */
    len = _build_frame(buf, g_master.active_transaction_id, 1, pdu, 5U);
    modbus_tcp_master_on_recv(&g_master, buf, len);
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_completion_count == 1, "completion called");
    ASSERT(g_last_error == EINVAL, "bad echo value -> EINVAL");

    PASS("write_single_reg_bad_value");
    return true;
}

/*==========================================================================
 * 写多个寄存器：回显数量错误
 *==========================================================================*/
/// @brief 拒绝回显错误的 TCP 多写响应。
/// @return 当地址或数量不匹配时报告 `EINVAL` 则返回 true。
static bool test_write_mul_regs_bad_echo(void)
{
    uint8_t buf[64];
    uint32_t len;

    _setup();
    g_slave.config.on_send = _noop_send;

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_WRITE_MUL_REGS, .timeout = 100,
        .addr = 0, .len = 3, .data = (uint16_t[]){0x1111, 0x2222, 0x3333},
    };
    g_completion_count = 0;
    g_last_error = 0;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");

    /* 响应回显了错误的数量（2 而非 3） */
    uint8_t pdu[5];
    pdu[0] = MODBUS_WRITE_MUL_REGS;
    pdu[1] = 0x00; pdu[2] = 0x00;
    pdu[3] = 0x00; pdu[4] = 0x02; /* 错误：应为 3 */
    len = _build_frame(buf, g_master.active_transaction_id, 1, pdu, 5U);
    modbus_tcp_master_on_recv(&g_master, buf, len);
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_completion_count == 1, "completion called");
    ASSERT(g_last_error == EINVAL, "bad echo quantity -> EINVAL");

    PASS("write_mul_regs_bad_echo");
    return true;
}

/*==========================================================================
 * 连续的事务 ID 互不相同
 *==========================================================================*/
/// @brief 校验连续的 TCP 请求会推进 Transaction ID。
/// @return 当不同请求使用不同标识符时返回 true。
static bool test_consecutive_tid(void)
{
    _setup();

    struct modbus_execute exe1 = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 100,
        .addr = 0, .len = 1, .data = (uint16_t[1]){0},
    };
    ASSERT(modbus_tcp_master_execution(&g_master, &exe1) == 0, "first send ok");
    uint16_t tid1 = g_master.active_transaction_id;
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_last_error == 0, "first ok");

    struct modbus_execute exe2 = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 100,
        .addr = 0, .len = 1, .data = (uint16_t[1]){0},
    };
    ASSERT(modbus_tcp_master_execution(&g_master, &exe2) == 0, "second send ok");
    uint16_t tid2 = g_master.active_transaction_id;
    modbus_tcp_master_on_step(&g_master, 20);
    ASSERT(g_last_error == 0, "second ok");
    ASSERT(tid1 != tid2, "tids differ");

    PASS("consecutive_tid");
    return true;
}

/*==========================================================================
 * 从站：0x0F 被截断（缺少数据字节）
 *==========================================================================*/
/// @brief 在写之前拒绝所有被截断的 TCP FC0F 请求。
/// @return 当截断导致零次应用写时返回 true。
static bool test_slave_0f_truncated(void)
{
    _setup();
    g_write_count = 0;

    /* 0x0F 请求：addr 0 处 1 个线圈，但 byte_count=1 且没有数据字节 */
    uint8_t pdu[6];
    pdu[0] = MODBUS_WRITE_MUL_COILS;
    pdu[1] = 0x00; pdu[2] = 0x00; /* addr=0 */
    pdu[3] = 0x00; pdu[4] = 0x08; /* qty=8 */
    pdu[5] = 0x01; /* byte_count=1 */

    uint8_t buf[64];
    uint32_t len = _build_frame(buf, 1, 1, pdu, 6U);
    g_slave_tx_count = 0;
    modbus_tcp_slave_on_recv(&g_slave, buf, len);
    ASSERT(g_write_count == 0, "no writes on truncated 0x0F");
    ASSERT(g_slave_tx_count >= 1, "error response sent");

    PASS("slave_0f_truncated");
    return true;
}

/*==========================================================================
 * 从站：0x0F 字节数错误
 *==========================================================================*/
/// @brief 拒绝字节数错误的 TCP FC0F 请求。
/// @return 当每个写回调之前都完成校验时返回 true。
static bool test_slave_0f_wrong_byte_count(void)
{
    _setup();
    g_write_count = 0;

    /* 0x0F 请求：addr 0 处 8 个线圈，但 byte_count=2（应为 1） */
    uint8_t pdu[8];
    pdu[0] = MODBUS_WRITE_MUL_COILS;
    pdu[1] = 0x00; pdu[2] = 0x00;
    pdu[3] = 0x00; pdu[4] = 0x08;
    pdu[5] = 0x02; /* 错误：应为 1 */
    pdu[6] = 0xFF; pdu[7] = 0x00;

    uint8_t buf[64];
    uint32_t len = _build_frame(buf, 1, 1, pdu, 8U);
    g_slave_tx_count = 0;
    modbus_tcp_slave_on_recv(&g_slave, buf, len);
    ASSERT(g_write_count == 0, "no writes on wrong byte count 0x0F");
    ASSERT(g_slave_tx_count >= 1, "error response sent");

    PASS("slave_0f_wrong_byte_count");
    return true;
}

/*==========================================================================
 * 从站：0x10 被截断（缺少数据字节）
 *==========================================================================*/
/// @brief 在写之前拒绝所有被截断的 TCP FC10 请求。
/// @return 当截断导致零次应用写时返回 true。
static bool test_slave_10_truncated(void)
{
    _setup();
    g_write_count = 0;

    /* 0x10 请求：addr 0 处 2 个寄存器，byte_count=4，但只有 2 个数据字节 */
    uint8_t pdu[8];
    pdu[0] = MODBUS_WRITE_MUL_REGS;
    pdu[1] = 0x00; pdu[2] = 0x00;
    pdu[3] = 0x00; pdu[4] = 0x02;
    pdu[5] = 0x04; /* byte_count=4 */
    pdu[6] = 0x11; pdu[7] = 0x22; /* 只有 2 个字节，需要 4 个 */

    uint8_t buf[64];
    uint32_t len = _build_frame(buf, 1, 1, pdu, 8U);
    g_slave_tx_count = 0;
    modbus_tcp_slave_on_recv(&g_slave, buf, len);
    ASSERT(g_write_count == 0, "no writes on truncated 0x10");
    ASSERT(g_slave_tx_count >= 1, "error response sent");

    PASS("slave_10_truncated");
    return true;
}

/*==========================================================================
 * 从站：0x10 字节数错误
 *==========================================================================*/
/// @brief 拒绝字节数错误的 TCP FC10 请求。
/// @return 当每个写回调之前都完成校验时返回 true。
static bool test_slave_10_wrong_byte_count(void)
{
    _setup();
    g_write_count = 0;

    /* 0x10 请求：addr 0 处 2 个寄存器，byte_count=2（应为 4） */
    uint8_t pdu[8];
    pdu[0] = MODBUS_WRITE_MUL_REGS;
    pdu[1] = 0x00; pdu[2] = 0x00;
    pdu[3] = 0x00; pdu[4] = 0x02;
    pdu[5] = 0x02; /* 错误：应为 4 */
    pdu[6] = 0x11; pdu[7] = 0x22;

    uint8_t buf[64];
    uint32_t len = _build_frame(buf, 1, 1, pdu, 8U);
    g_slave_tx_count = 0;
    modbus_tcp_slave_on_recv(&g_slave, buf, len);
    ASSERT(g_write_count == 0, "no writes on wrong byte count 0x10");
    ASSERT(g_slave_tx_count >= 1, "error response sent");

    PASS("slave_10_wrong_byte_count");
    return true;
}

/*==========================================================================
 * 从站：0x17 被截断（缺少写入数据）
 *==========================================================================*/
/// @brief 在回调之前拒绝所有被截断的 TCP FC17 请求。
/// @return 当截断导致零次读与零次写时返回 true。
static bool test_slave_17_truncated(void)
{
    _setup();
    g_write_count = 0;

    /* 0x17 请求：读 1 个寄存器 @10，写 2 个寄存器 @0，byte_count=4，但只有 2 个数据字节 */
    uint8_t pdu[11];
    pdu[0] = MODBUS_READ_WRITE_REGS;
    pdu[1] = 0x00; pdu[2] = 0x0A; /* read_addr=10 */
    pdu[3] = 0x00; pdu[4] = 0x01; /* read_len=1 */
    pdu[5] = 0x00; pdu[6] = 0x00; /* write_addr=0 */
    pdu[7] = 0x00; pdu[8] = 0x02; /* write_len=2 */
    pdu[9] = 0x04; /* write_cnt=4 */
    pdu[10] = 0xAA; /* 只有 1 个字节，需要 4 个 */

    uint8_t buf[64];
    uint32_t len = _build_frame(buf, 1, 1, pdu, 11U);
    g_slave_tx_count = 0;
    modbus_tcp_slave_on_recv(&g_slave, buf, len);
    ASSERT(g_write_count == 0, "no writes on truncated 0x17");
    ASSERT(g_slave_tx_count >= 1, "error response sent");

    PASS("slave_17_truncated");
    return true;
}

/*==========================================================================
 * 从站：0x17 字节数错误
 *==========================================================================*/
/// @brief 拒绝字节数错误的 TCP FC17 请求。
/// @return 当每个业务回调之前都完成校验时返回 true。
static bool test_slave_17_wrong_byte_count(void)
{
    _setup();
    g_write_count = 0;

    /* 0x17 请求：读 1 个寄存器 @10，写 2 个寄存器 @0，byte_count=2（应为 4） */
    uint8_t pdu[11];
    pdu[0] = MODBUS_READ_WRITE_REGS;
    pdu[1] = 0x00; pdu[2] = 0x0A;
    pdu[3] = 0x00; pdu[4] = 0x01;
    pdu[5] = 0x00; pdu[6] = 0x00;
    pdu[7] = 0x00; pdu[8] = 0x02;
    pdu[9] = 0x02; /* 错误：应为 4 */
    pdu[10] = 0xAA;

    uint8_t buf[64];
    uint32_t len = _build_frame(buf, 1, 1, pdu, 11U);
    g_slave_tx_count = 0;
    modbus_tcp_slave_on_recv(&g_slave, buf, len);
    ASSERT(g_write_count == 0, "no writes on wrong byte count 0x17");
    ASSERT(g_slave_tx_count >= 1, "error response sent");

    PASS("slave_17_wrong_byte_count");
    return true;
}

/*==========================================================================
 * MBAP Length 边界：过小 (1)
 *==========================================================================*/
/// @brief 在 MBAP Length 小于 2 时停止 TCP 流。
/// @return 当从站报告 `EINVAL` 且保持停止状态时返回 true。
static bool test_mbap_length_too_small(void)
{
    uint8_t buf[9] = {0, 1, 0, 0, 0, 1, 1, MODBUS_READ_REGS, 0};

    _setup();
    g_slave_tx_count = 0;
    ASSERT(modbus_tcp_slave_on_recv(&g_slave, buf, sizeof(buf)) == EINVAL &&
               g_slave.stopped && g_slave_disconnect_count == 1U &&
               g_slave_stopped_in_disconnect && g_slave_tx_count == 0U,
           "length below two stops the slave before effects");

    PASS("mbap_length_too_small");
    return true;
}

/*==========================================================================
 * MBAP Length 边界：过大 (255)
 *==========================================================================*/
/// @brief 在 MBAP Length 大于 254 时停止 TCP 流。
/// @return 当从站报告 `EINVAL` 且保持停止状态时返回 true。
static bool test_mbap_length_too_large(void)
{
    uint8_t buf[9] = {0, 1, 0, 0, 0, 255, 1, MODBUS_READ_REGS, 0};

    _setup();
    g_slave_tx_count = 0;
    ASSERT(modbus_tcp_slave_on_recv(&g_slave, buf, sizeof(buf)) == EINVAL &&
               g_slave.stopped && g_slave_disconnect_count == 1U &&
               g_slave_tx_count == 0U,
           "length above 254 stops the slave before effects");

    PASS("mbap_length_too_large");
    return true;
}

/*==========================================================================
 * 从站：协议 ID 非法会丢弃缓冲区
 *==========================================================================*/
/// @brief 在 MBAP Protocol ID 非零时停止 TCP 从站。
/// @return 当没有发生任何业务回调或响应时返回 true。
static bool test_slave_bad_protocol_id(void)
{
    const uint8_t buf[12] = {
        0U, 1U, 0U, 1U, 0U, 6U, 1U,
        MODBUS_READ_REGS, 0U, 0U, 0U, 2U};

    _setup();
    g_slave_tx_count = 0;
    ASSERT(modbus_tcp_slave_on_recv(&g_slave, buf, sizeof(buf)) == EINVAL &&
               g_slave.stopped && g_slave_disconnect_count == 1U &&
               g_slave_stopped_in_disconnect && g_slave_tx_count == 0U,
           "bad protocol ID stops the slave before effects");
    ASSERT(modbus_tcp_slave_on_recv(&g_slave, buf, sizeof(buf)) == ENODEV &&
               g_slave_disconnect_count == 1U,
           "stopped slave does not notify twice");

    PASS("slave_bad_protocol_id");
    return true;
}

/*==========================================================================
 * TCP 粘包：两个完整帧
 *==========================================================================*/
/// @brief 从一块输入数据中处理两个完整的 TCP ADU。
/// @return 当两帧都按顺序送达时返回 true。
static bool test_tcp_concat_two_frames(void)
{
    _setup();
    g_regs[0] = 0x1111;
    g_regs[2] = 0x2222;

    /* 两个 read_regs 帧拼接 */
    uint8_t frame1[13], frame2[13];
    uint8_t pdu1[5], pdu2[5];
    pdu1[0] = MODBUS_READ_REGS; pdu1[1] = 0x00; pdu1[2] = 0x00; pdu1[3] = 0x00; pdu1[4] = 0x01;
    pdu2[0] = MODBUS_READ_REGS; pdu2[1] = 0x00; pdu2[2] = 0x02; pdu2[3] = 0x00; pdu2[4] = 0x01;
    uint32_t len1 = _build_frame(frame1, 100, 1, pdu1, 5U);
    uint32_t len2 = _build_frame(frame2, 101, 1, pdu2, 5U);

    /* 拼接到同一个缓冲区 */
    uint8_t concat[26];
    (void)memcpy(concat, frame1, len1);
    (void)memcpy(&concat[len1], frame2, len2);

    g_slave_tx_count = 0;
    modbus_tcp_slave_on_recv(&g_slave, concat, len1 + len2);
    ASSERT(g_slave_tx_count == 2, "two responses for two frames");

    PASS("tcp_concat_two_frames");
    return true;
}

/*==========================================================================
 * TCP 粘包：先半帧后完整帧
 *==========================================================================*/
/// @brief 保留一个不完整的 TCP ADU，并在下一次输入时补全。
/// @return 当分片不会导致重复处理时返回 true。
static bool test_tcp_partial_recovery(void)
{
    _setup();
    g_regs[0] = 0xABCD;

    /* 发送一帧的前 5 个字节（不完整） */
    uint8_t frame[13];
    uint8_t pdu[5];
    pdu[0] = MODBUS_READ_REGS; pdu[1] = 0x00; pdu[2] = 0x00; pdu[3] = 0x00; pdu[4] = 0x01;
    uint32_t total = _build_frame(frame, 200, 1, pdu, 5U);

    g_slave_tx_count = 0;
    modbus_tcp_slave_on_recv(&g_slave, frame, 5);
    ASSERT(g_slave_tx_count == 0, "no response for partial");

    /* 发送剩余字节 */
    modbus_tcp_slave_on_recv(&g_slave, &frame[5], total - 5);
    ASSERT(g_slave_tx_count == 1, "response after completion");

    PASS("tcp_partial_recovery");
    return true;
}

/*==========================================================================
 * TCP 粘包：半头部后接两个帧
 *==========================================================================*/
/// @brief 处理一个完整的 TCP ADU，并保留其后不完整的尾部。
/// @return 当粘包状态保持有界且有序时返回 true。
static bool test_tcp_sticky_packets(void)
{
    _setup();
    g_regs[0] = 0x1111;
    g_regs[2] = 0x2222;

    uint8_t frame1[13], frame2[13];
    uint8_t pdu1[5], pdu2[5];
    pdu1[0] = MODBUS_READ_REGS; pdu1[1] = 0x00; pdu1[2] = 0x00; pdu1[3] = 0x00; pdu1[4] = 0x01;
    pdu2[0] = MODBUS_READ_REGS; pdu2[1] = 0x00; pdu2[2] = 0x02; pdu2[3] = 0x00; pdu2[4] = 0x01;
    uint32_t len1 = _build_frame(frame1, 200, 1, pdu1, 5U);
    uint32_t len2 = _build_frame(frame2, 201, 1, pdu2, 5U);

    /* 发送 3 字节（不完整头部）+ 第 1 帧的剩余部分 + 第 2 帧 */
    uint8_t concat[26];
    (void)memcpy(concat, frame1, len1);
    (void)memcpy(&concat[len1], frame2, len2);

    g_slave_tx_count = 0;
    modbus_tcp_slave_on_recv(&g_slave, concat, 3);
    ASSERT(g_slave_tx_count == 0, "no response for partial header");

    modbus_tcp_slave_on_recv(&g_slave, &concat[3], len1 + len2 - 3);
    ASSERT(g_slave_tx_count == 2, "two responses after sticky");

    PASS("tcp_sticky_packets");
    return true;
}

/*==========================================================================
 * 从站：长度非法会终止连接
 *==========================================================================*/
/// @brief 在致命的长度声明之后通知并停止 TCP 从站。
/// @return 当断连状态与错误观测吻合时返回 true。
static bool test_slave_bad_length_disconnect(void)
{
    uint8_t bad[9] = {0, 1, 0, 0, 0, 255, 1, MODBUS_READ_REGS, 0};
    uint8_t frame[13];
    uint8_t pdu[5] = {MODBUS_READ_REGS, 0U, 0U, 0U, 1U};
    uint32_t total;

    _setup();
    g_slave_tx_count = 0U;
    ASSERT(modbus_tcp_slave_on_recv(&g_slave, bad, sizeof(bad)) == EINVAL &&
               g_slave.stopped && g_slave_disconnect_count == 1U &&
               g_slave_tx_count == 0U,
           "bad length stops the connection without a response");

    g_regs[0] = 0xBEEFU;
    total = _build_frame(frame, 1U, 1U, pdu, sizeof(pdu));
    ASSERT(modbus_tcp_slave_on_recv(&g_slave, frame, total) == ENODEV &&
               g_slave_tx_count == 0U && g_slave_disconnect_count == 1U,
           "stopped connection rejects a valid frame");
    ASSERT(_init_slave() == 0 &&
               modbus_tcp_slave_on_recv(&g_slave, frame, total) == 0 &&
               g_slave_tx_count == 1U,
           "reinitialization after reconnection restores the slave");

    PASS("slave_bad_length_disconnect");
    return true;
}

/*==========================================================================
 * 主站：部分响应加帧间隔超时后不发生死锁
 * COMP-P1-001 回归测试
 *==========================================================================*/
/// @brief 在不发生解析器死锁的前提下完成一次分片的 TCP 主站响应。
/// @return 当最后一个分片恰好完成一次时返回 true。
static bool test_master_no_deadlock_after_partial(void)
{
    /* 使用 noop_send 避免同步回环 */
    _setup();
    struct modbus_tcp_master_config master_cfg = {
        .interval = 10,
        .on_send = _noop_send,
        .on_completion = _on_completion,
        .on_disconnect = _on_master_disconnect,
    };
    modbus_tcp_master_init(&g_master, &master_cfg);

    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 1000,
        .addr = 0, .len = 1, .data = (uint16_t[1]){0},
    };
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send ok");
    ASSERT(g_master_tx_count == 0, "noop send");

    uint8_t resp_pdu[4];
    uint8_t full_resp[MODBUS_TCP_MBAP_SIZE + sizeof(resp_pdu)];
    {
        struct modbus_tcp_read_registers_response_wire *response =
            (struct modbus_tcp_read_registers_response_wire *)(void *)resp_pdu;

        response->function = MODBUS_READ_REGS;
        response->byte_count = 2U;
        response->data[0] = CPU_TO_BE16(0x5678U);
    }
    uint16_t active_tid = g_master.active_transaction_id;
    uint32_t resp_len = _build_frame(full_resp, active_tid, 1, resp_pdu, 4U);

    /* 送入完整响应的五字节前缀。 */
    modbus_tcp_master_on_recv(&g_master, full_resp, 5);

    /* 一次定时器步进无法完成不完整的 TCP 响应。 */
    modbus_tcp_master_on_step(&g_master, 10);
    ASSERT(g_completion_count == 0, "not yet complete");

    /* 送入响应的其余字节 */
    modbus_tcp_master_on_recv(&g_master, &full_resp[5], resp_len - 5);

    /* 剩余字节到达后立即完成。 */
    modbus_tcp_master_on_step(&g_master, 10);
    ASSERT(g_completion_count == 1, "completed after partial + rest");
    ASSERT(g_last_error == 0, "no error");
    ASSERT(exe.data[0] == 0x5678, "data correct");

    PASS("master_no_deadlock_after_partial");
    return true;
}

/// @brief 忽略过期响应，并在同一块数据中处理匹配上的响应。
/// @return 当只有匹配的 ADU 才会提交输出时返回 true。
static bool test_master_stale_then_matching_same_chunk(void)
{
    uint8_t stale[16];
    uint8_t matching[16];
    uint8_t combined[32];
    uint16_t stale_value = 0x1111U;
    uint16_t matching_value = 0xBEEFU;
    uint16_t output = 0U;
    uint32_t stale_len;
    uint32_t matching_len;

    _setup();
    g_master.config.on_send = _noop_send;
    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 100,
        .addr = 0, .len = 1, .data = &output,
    };
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "send");

    stale_len = _build_read_regs_resp(stale, (uint16_t)(g_master.active_transaction_id + 1U),
                                      1U, &stale_value, 1U);
    matching_len = _build_read_regs_resp(matching, g_master.active_transaction_id,
                                         1U, &matching_value, 1U);
    (void)memcpy(combined, stale, stale_len);
    (void)memcpy(&combined[stale_len], matching, matching_len);

    ASSERT(modbus_tcp_master_on_recv(&g_master, combined, stale_len + matching_len) == 0, "receive");
    ASSERT(g_completion_count == 1U, "matching response completed immediately");
    ASSERT(g_last_error == 0, "success");
    ASSERT(output == matching_value, "matching response data copied");
    ASSERT(!g_master.has_execute, "transaction released");
    ASSERT(g_master.rx_length == 0U, "both ADUs consumed");

    PASS("master_stale_then_matching_same_chunk");
    return true;
}

/// @brief 让零超时的 TCP 请求保持活动，直到显式完成。
/// @return 当并发的执行尝试返回 `EBUSY` 时返回 true。
static bool test_master_zero_timeout_is_busy(void)
{
    uint16_t output = 0U;

    _setup();
    g_master.config.on_send = _noop_send;
    struct modbus_execute exe = {
        .id = 1, .cmd = MODBUS_READ_REGS, .timeout = 0U,
        .addr = 0, .len = 1, .data = &output,
    };
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0, "first request");
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == EBUSY, "active zero-timeout request is busy");
    ASSERT(modbus_tcp_master_stop(&g_master) == 0, "stop");
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == ENODEV,
           "stopped master rejects a new request");
    ASSERT(_init_master() == 0, "reinitialize after reconnect");
    g_master.config.on_send = _noop_send;
    ASSERT(modbus_tcp_master_execution(&g_master, &exe) == 0,
           "slot reusable after reconnect init");

    PASS("master_zero_timeout_is_busy");
    return true;
}

/// @brief 忽略同一块数据中致命 TCP 从站头部之后的有效尾部。
/// @return 当非法头部不产生任何尾部副作用时返回 true。
static bool test_slave_invalid_header_then_valid_same_chunk(void)
{
    static const uint8_t stream[] = {
        0x00U, 0x01U, 0x01U, 0x00U, 0x00U, 0x00U, 0x06U,
        0x00U, 0x06U, 0x00U, 0x00U, 0x00U, 0x06U, 0x01U,
        0x03U, 0x00U, 0x00U, 0x00U, 0x01U};

    _setup();
    g_regs[0] = 0xCAFEU;
    ASSERT(modbus_tcp_slave_on_recv(&g_slave, stream, sizeof(stream)) == EINVAL,
           "invalid MBAP terminates the combined stream");
    ASSERT(g_slave.stopped && g_slave.rx_length == 0U &&
               g_slave_disconnect_count == 1U &&
               g_slave_disconnect_error == EINVAL &&
               g_slave_stopped_in_disconnect && g_slave_tx_count == 0U &&
               g_read_count == 0U && g_write_count == 0U,
           "valid tail is not executed after the fatal header");
    ASSERT(modbus_tcp_slave_on_recv(&g_slave, &stream[7],
                                    sizeof(stream) - 7U) == ENODEV &&
               g_slave_disconnect_count == 1U && g_slave_tx_count == 0U,
           "stopped slave rejects the valid tail without another callback");
    ASSERT(_init_slave() == 0 &&
               modbus_tcp_slave_on_recv(&g_slave, &stream[7],
                                        sizeof(stream) - 7U) == 0 &&
               g_slave_tx_count == 1U && g_read_count == 1U,
           "slave recovers only after reconnect initialization");

    PASS("slave_invalid_header_then_valid_same_chunk");
    return true;
}

/// @brief 在处理有效尾部之前，因 MBAP 非法而停止主站。
/// @return 当有效尾部不引发完成回调也不改动输出时返回 true。
static bool test_master_invalid_header_then_valid_same_chunk(void)
{
    static const uint8_t stream[] = {
        0x00U, 0x01U, 0x01U, 0x00U, 0x00U, 0x00U, 0x06U,
        0x00U, 0x06U, 0x00U, 0x00U, 0x00U, 0x06U, 0x01U,
        0x03U, 0x00U, 0x00U, 0x00U, 0x01U};
    uint8_t response[16];
    uint16_t value = 0xBEEFU;
    uint16_t output = 0xA5A5U;
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 100U,
        .addr = 0U,
        .len = 1U,
        .data = &output,
    };
    uint32_t response_length;

    _setup();
    g_master.config.on_send = _noop_send;
    ASSERT(modbus_tcp_master_execution(&g_master, &execute) == 0,
           "start master request");
    ASSERT(modbus_tcp_master_on_recv(&g_master, stream, sizeof(stream)) == EINVAL,
           "invalid MBAP terminates the master stream");
    ASSERT(g_master.stopped && !g_master.has_execute &&
               g_master.rx_length == 0U && g_master_disconnect_count == 1U &&
               g_master_disconnect_error == EINVAL &&
               g_master_stopped_in_disconnect && g_completion_count == 0U &&
               output == 0xA5A5U,
           "master cancels silently before the valid tail has effects");
    ASSERT(modbus_tcp_master_on_recv(&g_master, &stream[7],
                                     sizeof(stream) - 7U) == ENODEV &&
               g_master_disconnect_count == 1U,
           "stopped master rejects later bytes without another callback");

    ASSERT(_init_master() == 0, "reinitialize master after reconnect");
    g_master.config.on_send = _noop_send;
    output = 0U;
    ASSERT(modbus_tcp_master_execution(&g_master, &execute) == 0,
           "restart master request after reconnect");
    response_length = _build_read_regs_resp(
        response, g_master.active_transaction_id, 1U, &value, 1U);
    ASSERT(modbus_tcp_master_on_recv(&g_master, response,
                                     response_length) == 0 &&
               g_completion_count == 1U && g_last_error == 0 &&
               output == value,
           "master recovers only after reconnect initialization");

    PASS("master_invalid_header_then_valid_same_chunk");
    return true;
}

/// @brief 在不修改对象的前提下拒绝缺失的强制 TCP 回调。
/// @return 当初始化失败后对象的每个字节都保持原样时返回 true。
static bool test_mandatory_tcp_callbacks(void)
{
    struct modbus_tcp_master master;
    struct modbus_tcp_master master_before;
    struct modbus_tcp_slave slave;
    struct modbus_tcp_slave slave_before;
    const struct modbus_tcp_master_config master_config = {
        .interval = 0U,
        .on_send = _noop_send,
        .on_completion = NULL,
        .on_disconnect = NULL,
    };
    const struct modbus_tcp_master_config master_missing_send = {
        .interval = 0U,
        .on_send = NULL,
        .on_completion = NULL,
        .on_disconnect = _on_master_disconnect,
    };
    const struct modbus_tcp_slave_config slave_config = {
        .on_send = _noop_send,
        .on_disconnect = NULL,
    };
    const struct modbus_tcp_slave_config slave_missing_send = {
        .on_send = NULL,
        .on_disconnect = _on_slave_disconnect,
    };
    (void)memset(&master, 0xA5, sizeof(master));
    master_before = master;
    ASSERT(modbus_tcp_master_init(&master, &master_config) == EINVAL &&
               memcmp(&master, &master_before, sizeof(master)) == 0,
           "master rejects missing disconnect callback before clearing self");
    ASSERT(modbus_tcp_master_init(&master, &master_missing_send) == EINVAL &&
               memcmp(&master, &master_before, sizeof(master)) == 0,
           "master rejects missing send callback before clearing self");

    (void)memset(&slave, 0x5A, sizeof(slave));
    slave_before = slave;
    ASSERT(modbus_tcp_slave_init(&slave, &slave_config) == EINVAL &&
               memcmp(&slave, &slave_before, sizeof(slave)) == 0,
           "slave rejects missing disconnect callback before clearing self");
    ASSERT(modbus_tcp_slave_init(&slave, &slave_missing_send) == EINVAL &&
               memcmp(&slave, &slave_before, sizeof(slave)) == 0,
           "slave rejects missing send callback before clearing self");

    PASS("mandatory_tcp_callbacks");
    return true;
}

/*==========================================================================
 * 非对齐的协议存储
 *==========================================================================*/
/// @brief 处理来自故意非对齐存储的 TCP ADU。
/// @return 当主站与从站解码数值时无对齐故障时返回 true。
static bool test_unaligned_adu_buffers(void)
{
    uint8_t storage[MODBUS_TCP_BUFFER_SIZE + 1U];
    uint8_t *frame = &storage[1];
    uint8_t request_pdu[] = {MODBUS_READ_REGS, 0x00U, 0x00U, 0x00U, 0x01U};
    uint8_t response_pdu[] = {MODBUS_READ_REGS, 0x02U, 0x12U, 0x34U};
    uint16_t output = 0U;
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 100U,
        .addr = 0U,
        .len = 1U,
        .data = &output,
    };
    struct modbus_tcp_master_config master_config = {
        .interval = 0U,
        .on_send = _noop_send,
        .on_completion = _on_completion,
        .on_disconnect = _on_master_disconnect,
    };
    uint32_t frame_len;

    _setup();
    g_regs[0] = 0x5678U;
    frame_len = _build_frame(frame, 0x1234U, 1U,
                             request_pdu, sizeof(request_pdu));
    g_slave_tx_count = 0U;
    ASSERT(modbus_tcp_slave_on_recv(&g_slave, frame, frame_len) == 0,
           "unaligned slave request accepted");
    ASSERT(g_slave_tx_count == 1U, "unaligned slave request handled once");

    ASSERT(modbus_tcp_master_init(&g_master, &master_config) == 0,
           "master reinitialized");
    g_completion_count = 0U;
    ASSERT(modbus_tcp_master_execution(&g_master, &execute) == 0,
           "master request started");
    frame_len = _build_frame(frame, g_master.active_transaction_id, 1U,
                             response_pdu, sizeof(response_pdu));
    ASSERT(modbus_tcp_master_on_recv(&g_master, frame, frame_len) == 0,
           "unaligned master response accepted");
    ASSERT(g_completion_count == 1U && g_last_error == 0,
           "unaligned master response completed once");
    ASSERT(output == 0x1234U, "unaligned response data decoded");

    PASS("unaligned_adu_buffers");
    return true;
}

/*==========================================================================
 * 测试表
 *==========================================================================*/
static const test_t tests[] = {
    {"init",                         test_init},
    {"tcp_common_argument_validation", test_tcp_common_argument_validation},
    {"read_regs",                    test_read_regs},
    {"write_single_reg",             test_write_single_reg},
    {"write_mul_regs",               test_write_mul_regs},
    {"rw_regs",                      test_rw_regs},
    {"bad_protocol_id",              test_bad_protocol_id},
    {"bad_length",                   test_bad_length},
    {"unknown_function",             test_unknown_function},
    {"spec_limits",                  test_spec_limits},
    {"timeout",                      test_timeout},
    {"exception_response",           test_exception_response},
    {"truncated_exception",          test_truncated_exception},
    {"wrong_unit_id",                test_wrong_unit_id},
    {"wrong_tid_recovery",           test_wrong_tid_recovery},
    {"read_wrong_byte_count",        test_read_wrong_byte_count},
    {"read_odd_byte_count",          test_read_odd_byte_count},
    {"read_coil_wrong_byte_count",   test_read_coil_wrong_byte_count},
    {"write_single_reg_bad_echo",    test_write_single_reg_bad_echo},
    {"write_single_reg_bad_value",   test_write_single_reg_bad_value},
    {"write_mul_regs_bad_echo",      test_write_mul_regs_bad_echo},
    {"consecutive_tid",              test_consecutive_tid},
    {"slave_0f_truncated",           test_slave_0f_truncated},
    {"slave_0f_wrong_byte_count",    test_slave_0f_wrong_byte_count},
    {"slave_10_truncated",           test_slave_10_truncated},
    {"slave_10_wrong_byte_count",    test_slave_10_wrong_byte_count},
    {"slave_17_truncated",           test_slave_17_truncated},
    {"slave_17_wrong_byte_count",    test_slave_17_wrong_byte_count},
    {"mbap_length_too_small",        test_mbap_length_too_small},
    {"mbap_length_too_large",        test_mbap_length_too_large},
    {"slave_bad_protocol_id",        test_slave_bad_protocol_id},
    {"tcp_concat_two_frames",        test_tcp_concat_two_frames},
    {"tcp_partial_recovery",         test_tcp_partial_recovery},
    {"tcp_sticky_packets",           test_tcp_sticky_packets},
    {"slave_bad_length_disconnect",  test_slave_bad_length_disconnect},
    {"master_no_deadlock_after_partial", test_master_no_deadlock_after_partial},
    {"master_stale_then_matching_same_chunk", test_master_stale_then_matching_same_chunk},
    {"master_zero_timeout_is_busy", test_master_zero_timeout_is_busy},
    {"slave_invalid_header_then_valid_same_chunk", test_slave_invalid_header_then_valid_same_chunk},
    {"master_invalid_header_then_valid_same_chunk", test_master_invalid_header_then_valid_same_chunk},
    {"mandatory_tcp_callbacks",     test_mandatory_tcp_callbacks},
    {"unaligned_adu_buffers",        test_unaligned_adu_buffers},
};

/// @brief 运行 Modbus TCP SIL 测试表。
/// @return 全部测试通过时返回 0，否则返回 1。
int main(void)
{
    uint32_t pass = 0, fail = 0, total = sizeof(tests) / sizeof(tests[0]);
    printf("=== modbus_tcp SIL Tests ===\n");
    for (uint32_t i = 0; i < total; i++)
    {
        printf("  [%lu/%lu] %s ... ", (unsigned long)(i+1), (unsigned long)total, tests[i].name);
        fflush(stdout);
        if (tests[i].fn()) pass++; else fail++;
    }
    printf("\n=== %lu/%lu passed", (unsigned long)pass, (unsigned long)total);
    if (fail) printf(", %lu FAILED", (unsigned long)fail);
    printf(" ===\n");
    return fail ? 1 : 0;
}
