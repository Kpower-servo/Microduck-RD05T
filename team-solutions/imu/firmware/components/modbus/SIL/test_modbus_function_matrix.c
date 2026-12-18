/// @file  test_modbus_function_matrix.c
/// @brief 独立的 Modbus 功能码与异常向量 SIL 测试。

#include <stdio.h>
#include <string.h>

#include "compat.h"
#include "base.h"
#include "modbus.h"
#include "modbus_rtu.h"
#include "modbus_rtu_master.h"
#include "modbus_rtu_slave.h"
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

typedef struct
{
    const char *name;
    test_fn fn;
} test_t;

static uint8_t g_tx[MODBUS_RTU_BUFFER_SIZE];
static uint32_t g_tx_len;
static uint32_t g_tx_count;
static uint32_t g_completion_count;
static error_t g_completion_result;
static bool g_completion_had_active_request;
static uint32_t g_read_count;
static uint32_t g_write_count;
static struct modbus_message g_last_write;
static bool g_last_write_valid;
static uint32_t g_master_disconnect_count;
static uint32_t g_slave_disconnect_count;
static error_t g_master_disconnect_error;
static error_t g_slave_disconnect_error;
static bool g_master_stopped_in_disconnect;
static bool g_slave_stopped_in_disconnect;

static const uint8_t g_discrete_bytes[3] = {0xACU, 0xDBU, 0x35U};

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

/// @brief 捕获一次 RTU 主站的终态完成。
/// @param self [in] 其事务已完成的主站。
/// @param result [in] 终态事务结果。
static void _on_rtu_completion(modbus_rtu_master_t self, error_t result)
{
    g_completion_count++;
    g_completion_result = result;
    g_completion_had_active_request = self->has_execute;
    g_tx_len = self->length;
}

/// @brief 捕获一次 TCP 主站的终态完成。
/// @param self [in] 其事务已完成的主站。
/// @param result [in] 终态事务结果。
static void _on_tcp_completion(modbus_tcp_master_t self, error_t result)
{
    g_completion_count++;
    g_completion_result = result;
    g_completion_had_active_request = self->has_execute;
    g_tx_len = self->rx_length;
}

/// @brief 记录一次 TCP 主站的致命停止通知。
/// @param self [in] 已置于停止状态的主站。
/// @param error [in] 致命的流错误。
static void _on_master_disconnect(modbus_tcp_master_t self, error_t error)
{
    g_master_disconnect_count++;
    g_master_disconnect_error = error;
    g_master_stopped_in_disconnect = self->stopped;
    g_tx_len = self->rx_length;
}

/// @brief 记录一次 TCP 从站的致命停止通知。
/// @param self [in] 已置于停止状态的从站。
/// @param error [in] 致命的流错误。
static void _on_slave_disconnect(modbus_tcp_slave_t self, error_t error)
{
    g_slave_disconnect_count++;
    g_slave_disconnect_error = error;
    g_slave_stopped_in_disconnect = self->stopped;
    g_tx_len = self->rx_length;
}

/// @brief 为 FC02 与 FC04 的从站读操作提供规范示例中的数值。
/// @param message [in,out] 接收数值的调用期读消息。
/// @return 属于向量地址时返回 0，否则返回 `EFAULT`。
static modbus_exception_t _on_read(struct modbus_message *message)
{
    g_read_count++;
    if (message->cmd == MODBUS_READ_INPUT_COIL)
    {
        const uint16_t offset = (uint16_t)(message->addr - 0x00C4U);
        if (offset >= 22U)
        {
            return EFAULT;
        }
        message->data = U8_GET_FIELD(
            g_discrete_bytes[offset / 8U],
            7U - (uint32_t)(offset % 8U), 1U);
        return 0;
    }
    if ((message->cmd == MODBUS_READ_INPUT_REGS) &&
        (message->addr == 0x0008U))
    {
        message->data = 0x000AU;
        return 0;
    }
    return EFAULT;
}

/// @brief 捕获一次 FC05 写操作，用于精确校验地址与数值。
/// @param message [in] 调用期写消息。
/// @return 记录该次写操作后返回 0。
static modbus_exception_t _on_write(const struct modbus_message *message)
{
    g_write_count++;
    g_last_write = *message;
    g_last_write_valid = true;
    return 0;
}

/// @brief 在各向量之间复位可观测的回调状态。
static void _reset_observation(void)
{
    (void)memset(g_tx, 0, sizeof(g_tx));
    (void)memset(&g_last_write, 0, sizeof(g_last_write));
    g_tx_len = 0U;
    g_tx_count = 0U;
    g_completion_count = 0U;
    g_completion_result = ENODEV;
    g_completion_had_active_request = true;
    g_read_count = 0U;
    g_write_count = 0U;
    g_last_write_valid = false;
    g_master_disconnect_count = 0U;
    g_slave_disconnect_count = 0U;
    g_master_disconnect_error = 0;
    g_slave_disconnect_error = 0;
    g_master_stopped_in_disconnect = false;
    g_slave_stopped_in_disconnect = false;
}

/// @brief 以规范示例中的单元 ID 初始化一个 RTU 从站。
/// @param slave [out] 调用方持有的 RTU 从站夹具。
/// @param node [out] 作为 Unit ID 0x11 挂接的调用方持有的节点。
/// @return 当初始化与注册均成功时返回 true。
static bool _rtu_slave_setup(struct modbus_rtu_slave *slave,
                             struct modbus_slave *node)
{
    const struct modbus_rtu_slave_config config = {
        .interval = 1U,
        .on_send = _on_send,

    };

    if (modbus_rtu_slave_init(slave, &config) != 0)
    {
        return false;
    }
    if (modbus_slave_node_init(node, 0x11U, _on_read, _on_write) != 0)
    {
        return false;
    }
    return modbus_rtu_slave_add_node(slave, node) == 0;
}

/// @brief 以规范示例中的单元 ID 初始化一个 TCP 从站。
/// @param slave [out] 调用方持有的 TCP 从站夹具。
/// @param node [out] 作为 Unit ID 0x11 挂接的调用方持有的节点。
/// @return 当初始化与注册均成功时返回 true。
static bool _tcp_slave_setup(struct modbus_tcp_slave *slave,
                             struct modbus_slave *node)
{
    const struct modbus_tcp_slave_config config = {
        .on_send = _on_send,

        .on_disconnect = _on_slave_disconnect,
    };

    if (modbus_tcp_slave_init(slave, &config) != 0)
    {
        return false;
    }
    if (modbus_slave_node_init(node, 0x11U, _on_read, _on_write) != 0)
    {
        return false;
    }
    return modbus_tcp_slave_add_node(slave, node) == 0;
}

/// @brief 以规范向量检验 FC02 的 RTU 主站与从站。
/// @return 当主站与从站都与独立的线路向量吻合时返回 true。
static bool test_rtu_fc02_official_vector(void)
{
    static const uint8_t request[8] = {
        0x11U, 0x02U, 0x00U, 0xC4U, 0x00U, 0x16U, 0xBAU, 0xA9U};
    static const uint8_t response[8] = {
        0x11U, 0x02U, 0x03U, 0xACU, 0xDBU, 0x35U, 0x20U, 0x18U};
    struct modbus_rtu_master master;
    struct modbus_rtu_slave slave;
    struct modbus_slave node;
    uint16_t values[22] = {0};
    const struct modbus_rtu_master_config master_config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_completion = _on_rtu_completion,
    };
    const struct modbus_execute execute = {
        .id = 0x11U,
        .cmd = MODBUS_READ_INPUT_COIL,
        .timeout = 10U,
        .addr = 0x00C4U,
        .len = 22U,
        .data = values,
    };

    _reset_observation();
    ASSERT(modbus_rtu_master_init(&master, &master_config) == 0,
           "initialize RTU master");
    ASSERT(modbus_rtu_master_execution(&master, &execute) == 0,
           "start FC02 request");
    ASSERT(g_tx_len == sizeof(request) &&
           memcmp(g_tx, request, sizeof(request)) == 0,
           "FC02 request matches official wire vector");
    ASSERT(modbus_rtu_master_on_recv(&master, response, sizeof(response)) == 0 &&
           modbus_rtu_master_on_step(&master, 1U) == 0,
           "parse FC02 response");
    ASSERT(g_completion_count == 1U && g_completion_result == 0,
           "FC02 master completes once");
    for (uint16_t i = 0U; i < 22U; i++)
    {
        ASSERT(values[i] ==
                   U8_GET_FIELD(g_discrete_bytes[i / 8U],
                                7U - (uint32_t)(i % 8U), 1U),
               "FC02 bit order is LSB first");
    }

    _reset_observation();
    ASSERT(_rtu_slave_setup(&slave, &node), "initialize RTU slave");
    ASSERT(modbus_rtu_slave_on_recv(&slave, request, sizeof(request)) == 0 &&
           modbus_rtu_slave_on_step(&slave, 1U) == 0,
           "execute FC02 slave request");
    ASSERT(g_read_count == 22U, "FC02 slave reads every addressed discrete input");
    ASSERT(g_tx_len == sizeof(response) &&
           memcmp(g_tx, response, sizeof(response)) == 0,
           "FC02 slave response matches official wire vector");

    PASS("rtu_fc02_official_vector");
    return true;
}

/// @brief 以规范向量检验 FC04 的 RTU 主站与从站。
/// @return 当主站与从站都与独立的线路向量吻合时返回 true。
static bool test_rtu_fc04_official_vector(void)
{
    static const uint8_t request[8] = {
        0x11U, 0x04U, 0x00U, 0x08U, 0x00U, 0x01U, 0xB2U, 0x98U};
    static const uint8_t response[7] = {
        0x11U, 0x04U, 0x02U, 0x00U, 0x0AU, 0xF8U, 0xF4U};
    struct modbus_rtu_master master;
    struct modbus_rtu_slave slave;
    struct modbus_slave node;
    uint16_t value = 0U;
    const struct modbus_rtu_master_config master_config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_completion = _on_rtu_completion,
    };
    const struct modbus_execute execute = {
        .id = 0x11U,
        .cmd = MODBUS_READ_INPUT_REGS,
        .timeout = 10U,
        .addr = 0x0008U,
        .len = 1U,
        .data = &value,
    };

    _reset_observation();
    ASSERT(modbus_rtu_master_init(&master, &master_config) == 0,
           "initialize RTU master");
    ASSERT(modbus_rtu_master_execution(&master, &execute) == 0,
           "start FC04 request");
    ASSERT(g_tx_len == sizeof(request) &&
           memcmp(g_tx, request, sizeof(request)) == 0,
           "FC04 request matches official wire vector");
    ASSERT(modbus_rtu_master_on_recv(&master, response, sizeof(response)) == 0 &&
           modbus_rtu_master_on_step(&master, 1U) == 0,
           "parse FC04 response");
    ASSERT(g_completion_count == 1U && g_completion_result == 0 &&
           value == 0x000AU,
           "FC04 master returns the input register");

    _reset_observation();
    ASSERT(_rtu_slave_setup(&slave, &node), "initialize RTU slave");
    ASSERT(modbus_rtu_slave_on_recv(&slave, request, sizeof(request)) == 0 &&
           modbus_rtu_slave_on_step(&slave, 1U) == 0,
           "execute FC04 slave request");
    ASSERT(g_read_count == 1U, "FC04 slave reads one input register");
    ASSERT(g_tx_len == sizeof(response) &&
           memcmp(g_tx, response, sizeof(response)) == 0,
           "FC04 slave response matches official wire vector");

    PASS("rtu_fc04_official_vector");
    return true;
}

/// @brief 以规范向量检验 FC05 的 RTU 主站与从站。
/// @return 当主站与从站都与独立的线路向量吻合时返回 true。
static bool test_rtu_fc05_official_vector(void)
{
    static const uint8_t request[8] = {
        0x11U, 0x05U, 0x00U, 0xACU, 0xFFU, 0x00U, 0x4EU, 0x8BU};
    struct modbus_rtu_master master;
    struct modbus_rtu_slave slave;
    struct modbus_slave node;
    uint16_t value = 1U;
    const struct modbus_rtu_master_config master_config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_completion = _on_rtu_completion,
    };
    const struct modbus_execute execute = {
        .id = 0x11U,
        .cmd = MODBUS_WRITE_SINGLE_COIL,
        .timeout = 10U,
        .addr = 0x00ACU,
        .len = 1U,
        .data = &value,
    };

    _reset_observation();
    ASSERT(modbus_rtu_master_init(&master, &master_config) == 0,
           "initialize RTU master");
    ASSERT(modbus_rtu_master_execution(&master, &execute) == 0,
           "start FC05 request");
    ASSERT(g_tx_len == sizeof(request) &&
           memcmp(g_tx, request, sizeof(request)) == 0,
           "FC05 request matches official wire vector");
    ASSERT(modbus_rtu_master_on_recv(&master, request, sizeof(request)) == 0 &&
           modbus_rtu_master_on_step(&master, 1U) == 0,
           "parse FC05 echo response");
    ASSERT(g_completion_count == 1U && g_completion_result == 0,
           "FC05 master validates exact echo");

    _reset_observation();
    ASSERT(_rtu_slave_setup(&slave, &node), "initialize RTU slave");
    ASSERT(modbus_rtu_slave_on_recv(&slave, request, sizeof(request)) == 0 &&
           modbus_rtu_slave_on_step(&slave, 1U) == 0,
           "execute FC05 slave request");
    ASSERT(g_write_count == 1U &&
           g_last_write.cmd == MODBUS_WRITE_SINGLE_COIL &&
           g_last_write.addr == 0x00ACU && g_last_write.data == 1U,
           "FC05 slave decodes ON as one");
    ASSERT(g_tx_len == sizeof(request) &&
           memcmp(g_tx, request, sizeof(request)) == 0,
           "FC05 slave echoes the exact request");

    PASS("rtu_fc05_official_vector");
    return true;
}

/// @brief 由一个独立的 PDU 向量构建一个完整的 Modbus TCP ADU。
/// @param adu [out] 足以容纳完整 ADU 的存储空间。
/// @param transaction_id [in] 事务标识符。
/// @param unit_id [in] 单元标识符。
/// @param pdu [in] 本次调用借用的独立 PDU 字节。
/// @param pdu_len [in] PDU 长度，单位字节。
/// @return 完整 ADU 的长度，单位字节。
static uint32_t _build_tcp_adu(uint8_t *adu, uint16_t transaction_id,
                               uint8_t unit_id, const uint8_t *pdu,
                               uint16_t pdu_len)
{
    struct modbus_tcp_mbap_wire *header =
        (struct modbus_tcp_mbap_wire *)(void *)adu;

    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(transaction_id),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16((uint16_t)(1U + pdu_len)),
        .unit_id = unit_id,
    };

    (void)memcpy(&adu[MODBUS_TCP_MBAP_SIZE], pdu, pdu_len);
    return MODBUS_TCP_MBAP_SIZE + pdu_len;
}

/// @brief 让一个 FC02、FC04 或 FC05 的 TCP 请求流经两个端点。
/// @param command [in] 该向量所检验的功能码。
/// @param address [in] 请求地址。
/// @param quantity_or_value [in] 读数量或单写数值的选择器。
/// @param response_pdu [in] 独立的预期响应 PDU。
/// @param response_pdu_len [in] 预期响应 PDU 的长度，单位字节。
/// @return 当主站与从站路径都与向量吻合时返回 true。
static bool _run_tcp_vector(modbus_cmd_t command, uint16_t address,
                            uint16_t quantity_or_value,
                            const uint8_t *response_pdu,
                            uint16_t response_pdu_len)
{
    struct modbus_tcp_master master;
    struct modbus_tcp_slave slave;
    struct modbus_slave node;
    uint16_t values[22] = {0};
    struct modbus_execute execute = {
        .id = 0x11U,
        .cmd = command,
        .timeout = 10U,
        .addr = address,
        .len = (command == MODBUS_WRITE_SINGLE_COIL) ? 1U : quantity_or_value,
        .data = values,
    };
    const struct modbus_tcp_master_config master_config = {
        .interval = 0U,
        .on_send = _on_send,
        .on_completion = _on_tcp_completion,
        .on_disconnect = _on_master_disconnect,
    };
    union
    {
        struct modbus_tcp_read_request_wire read;
        struct modbus_tcp_write_single_wire write;
        uint8_t bytes[5];
    } request_pdu;
    uint8_t request_adu[12];
    uint8_t response_adu[16];
    uint32_t request_len;
    uint32_t response_len;

    if (command == MODBUS_WRITE_SINGLE_COIL)
    {
        values[0] = (quantity_or_value != 0U) ? 1U : 0U;
        request_pdu.write = (struct modbus_tcp_write_single_wire){
            .function = (uint8_t)command,
            .address = CPU_TO_BE16(address),
            .value = CPU_TO_BE16(values[0] ? 0xFF00U : 0x0000U),
        };
    }
    else
    {
        request_pdu.read = (struct modbus_tcp_read_request_wire){
            .function = (uint8_t)command,
            .address = CPU_TO_BE16(address),
            .quantity = CPU_TO_BE16(quantity_or_value),
        };
    }
    request_len = _build_tcp_adu(request_adu, 1U, 0x11U,
                                 request_pdu.bytes,
                                 sizeof(request_pdu.bytes));
    response_len = _build_tcp_adu(response_adu, 1U, 0x11U,
                                  response_pdu, response_pdu_len);

    _reset_observation();
    ASSERT(modbus_tcp_master_init(&master, &master_config) == 0,
           "initialize TCP master");
    ASSERT(modbus_tcp_master_execution(&master, &execute) == 0,
           "start TCP request");
    ASSERT(g_tx_len == request_len &&
           memcmp(g_tx, request_adu, request_len) == 0,
           "TCP master request matches independent MBAP/PDU vector");
    ASSERT(modbus_tcp_master_on_recv(&master, response_adu, response_len) == 0,
           "feed TCP response");
    ASSERT(g_completion_count == 1U && g_completion_result == 0,
           "TCP request completes once");
    if (command == MODBUS_READ_INPUT_COIL)
    {
        for (uint16_t i = 0U; i < quantity_or_value; i++)
        {
            ASSERT(values[i] ==
                       U8_GET_FIELD(g_discrete_bytes[i / 8U],
                                    7U - (uint32_t)(i % 8U), 1U),
                   "TCP FC02 bit order");
        }
    }
    if (command == MODBUS_READ_INPUT_REGS)
    {
        ASSERT(values[0] == 0x000AU, "TCP FC04 register value");
    }

    _reset_observation();
    ASSERT(_tcp_slave_setup(&slave, &node), "initialize TCP slave");
    ASSERT(modbus_tcp_slave_on_recv(&slave, request_adu, request_len) == 0,
           "execute TCP slave request");
    ASSERT(g_tx_len == response_len &&
           memcmp(g_tx, response_adu, response_len) == 0,
           "TCP slave response matches independent vector");
    return true;
}

/// @brief 覆盖 Modbus TCP 主站与从站路径上的 FC02。
/// @return 当 FC02 往返结果与向量吻合时返回 true。
static bool test_tcp_fc02_roundtrip(void)
{
    static const uint8_t response_pdu[5] = {
        0x02U, 0x03U, 0xACU, 0xDBU, 0x35U};

    ASSERT(_run_tcp_vector(MODBUS_READ_INPUT_COIL, 0x00C4U, 22U,
                           response_pdu, sizeof(response_pdu)),
           "TCP FC02 roundtrip");
    PASS("tcp_fc02_roundtrip");
    return true;
}

/// @brief 覆盖 Modbus TCP 主站与从站路径上的 FC04。
/// @return 当 FC04 往返结果与向量吻合时返回 true。
static bool test_tcp_fc04_roundtrip(void)
{
    static const uint8_t response_pdu[4] = {
        0x04U, 0x02U, 0x00U, 0x0AU};

    ASSERT(_run_tcp_vector(MODBUS_READ_INPUT_REGS, 0x0008U, 1U,
                           response_pdu, sizeof(response_pdu)),
           "TCP FC04 roundtrip");
    PASS("tcp_fc04_roundtrip");
    return true;
}

/// @brief 覆盖 Modbus TCP 主站与从站路径上的 FC05。
/// @return 当 FC05 往返结果与向量吻合时返回 true。
static bool test_tcp_fc05_roundtrip(void)
{
    static const uint8_t response_pdu[5] = {
        0x05U, 0x00U, 0xACU, 0xFFU, 0x00U};

    ASSERT(_run_tcp_vector(MODBUS_WRITE_SINGLE_COIL, 0x00ACU, 1U,
                           response_pdu, sizeof(response_pdu)),
           "TCP FC05 roundtrip");
    ASSERT(g_write_count == 1U && g_last_write.data == 1U,
           "TCP FC05 invokes one ON write");
    PASS("tcp_fc05_roundtrip");
    return true;
}

/// @brief 接受 TCP 上所有非保留的标准 Modbus 异常码。
/// @return 当每个异常都映射到预期的 `errno.h` 值时返回 true。
static bool test_tcp_exception_code_matrix(void)
{
    static const struct
    {
        uint8_t code;
        error_t expected;
    } cases[] = {
        {1U, ENOTSUP}, {2U, EFAULT}, {3U, EINVAL}, {4U, ENODEV},
        {5U, EBUSY}, {6U, EBUSY}, {8U, EFAULT},
        {10U, ENODEV}, {11U, ENODEV},
    };
    const struct modbus_tcp_master_config config = {
        .interval = 0U,
        .on_send = _on_send,
        .on_completion = _on_tcp_completion,
        .on_disconnect = _on_master_disconnect,
    };
    uint16_t value = 0U;
    const struct modbus_execute execute = {
        .id = 0x11U,
        .cmd = MODBUS_READ_INPUT_REGS,
        .timeout = 10U,
        .addr = 0x0008U,
        .len = 1U,
        .data = &value,
    };

    for (uint32_t i = 0U; i < (uint32_t)(sizeof(cases) / sizeof(cases[0])); i++)
    {
        struct modbus_tcp_master master;
        uint8_t response[9];
        const uint8_t pdu[2] = {0x84U, cases[i].code};

        _reset_observation();
        ASSERT(modbus_tcp_master_init(&master, &config) == 0,
               "initialize exception-matrix master");
        ASSERT(modbus_tcp_master_execution(&master, &execute) == 0,
               "start exception-matrix request");
        ASSERT(_build_tcp_adu(response, 1U, 0x11U, pdu, sizeof(pdu)) ==
                   sizeof(response),
               "build exact exception ADU");
        ASSERT(modbus_tcp_master_on_recv(&master, response,
                                         sizeof(response)) == 0,
               "feed standard exception");
        if ((g_completion_count != 1U) ||
            (g_completion_result != cases[i].expected))
        {
            printf("  FAIL: TCP exception %u expected errno %d, got %d (line %d)\n",
                   (unsigned int)cases[i].code, (int)cases[i].expected,
                   (int)g_completion_result, __LINE__);
            return false;
        }
    }

    PASS("tcp_exception_code_matrix");
    return true;
}

/// @brief 接受 RTU 上所有非保留的标准 Modbus 异常码。
/// @return 当每个异常都映射到预期的 `errno.h` 值时返回 true。
static bool test_rtu_exception_code_matrix(void)
{
    static const struct
    {
        uint8_t code;
        error_t expected;
    } cases[] = {
        {1U, ENOTSUP}, {2U, EFAULT}, {3U, EINVAL}, {4U, ENODEV},
        {5U, EBUSY}, {6U, EBUSY}, {8U, EFAULT},
        {10U, ENODEV}, {11U, ENODEV},
    };
    const struct modbus_rtu_master_config config = {
        .interval = 1U,
        .on_send = _on_send,
        .on_completion = _on_rtu_completion,
    };
    uint16_t value = 0U;
    const struct modbus_execute execute = {
        .id = 0x11U,
        .cmd = MODBUS_READ_INPUT_REGS,
        .timeout = 10U,
        .addr = 0x0008U,
        .len = 1U,
        .data = &value,
    };

    for (uint32_t i = 0U; i <
         (uint32_t)(sizeof(cases) / sizeof(cases[0])); i++)
    {
        struct modbus_rtu_master master;
        uint8_t response[5] = {
            0x11U, 0x84U, cases[i].code, 0U, 0U};
        const uint16_t crc = modbus_crc(response, 3U);

        ((struct modbus_rtu_crc_wire *)(void *)&response[3])->crc =
            CPU_TO_LE16(crc);
        _reset_observation();
        ASSERT(modbus_rtu_master_init(&master, &config) == 0,
               "initialize RTU exception-matrix master");
        ASSERT(modbus_rtu_master_execution(&master, &execute) == 0,
               "start RTU exception-matrix request");
        ASSERT(modbus_rtu_master_on_recv(&master, response,
                                         sizeof(response)) == 0 &&
               modbus_rtu_master_on_step(&master, 1U) == 0,
               "feed standard RTU exception");
        if ((g_completion_count != 1U) ||
            (g_completion_result != cases[i].expected))
        {
            printf("  FAIL: RTU exception %u expected errno %d, got %d (line %d)\n",
                   (unsigned int)cases[i].code, (int)cases[i].expected,
                   (int)g_completion_result, __LINE__);
            return false;
        }
    }

    PASS("rtu_exception_code_matrix");
    return true;
}

/// @brief 对没有读实现的 RTU 单元返回 Illegal Function。
/// @return 当从站发出异常码 01 时返回 true。
static bool test_rtu_missing_callback_exception(void)
{
    struct modbus_rtu_slave slave;
    struct modbus_slave node;
    uint16_t response_crc;
    const struct modbus_rtu_slave_config config = {
        .interval = 1U,
        .on_send = _on_send,

    };
    uint8_t request[8] = {
        0x11U, MODBUS_READ_REGS, 0x00U, 0x00U,
        0x00U, 0x01U, 0x00U, 0x00U};
    uint8_t truncated[6] = {
        0x11U, MODBUS_READ_REGS, 0x00U, 0x00U, 0x00U, 0x00U};
    uint16_t crc = modbus_crc(request, 6U);

    ((struct modbus_rtu_crc_wire *)(void *)&request[6])->crc =
        CPU_TO_LE16(crc);
    crc = modbus_crc(truncated, 4U);
    ((struct modbus_rtu_crc_wire *)(void *)&truncated[4])->crc =
        CPU_TO_LE16(crc);
    ASSERT(modbus_rtu_slave_init(&slave, &config) == 0,
           "initialize RTU slave without root callbacks");
    ASSERT(modbus_slave_node_init(&node, 0x11U, NULL, NULL) == 0 &&
           modbus_rtu_slave_add_node(&slave, &node) == 0,
           "register unimplemented RTU unit");
    _reset_observation();
    ASSERT(modbus_rtu_slave_on_recv(&slave, truncated,
                                    sizeof(truncated)) == 0 &&
               modbus_rtu_slave_on_step(&slave, 1U) == 0 &&
               g_tx_len == 0U,
           "RTU exact length is validated before callback availability");
    _reset_observation();
    ASSERT(modbus_rtu_slave_on_recv(&slave, request, sizeof(request)) == 0 &&
           modbus_rtu_slave_on_step(&slave, 1U) == 0,
           "process unsupported RTU operation");
    ASSERT(g_tx_len == 5U && g_tx[0] == 0x11U &&
           g_tx[1] == 0x83U &&
           g_tx[2] == MODBUS_EXCEPTION_ILLEGAL_FUNCTION,
           "RTU unit returns exception 01 instead of silent discard");
    (void)memcpy(&response_crc, &g_tx[3], sizeof(response_crc));
    ASSERT(modbus_crc(g_tx, 3U) == LE16_TO_CPU(response_crc),
           "RTU exception CRC is valid");

    PASS("rtu_missing_callback_exception");
    return true;
}

/// @brief 对没有读实现的 TCP 单元返回 Illegal Function。
/// @return 当从站发出异常码 01 时返回 true。
static bool test_tcp_missing_callback_exception(void)
{
    struct modbus_tcp_slave slave;
    struct modbus_slave node;
    const struct modbus_tcp_slave_config config = {
        .on_send = _on_send,

        .on_disconnect = _on_slave_disconnect,
    };
    static const uint8_t pdu[5] = {
        MODBUS_READ_REGS, 0x00U, 0x00U, 0x00U, 0x01U};
    static const uint8_t truncated_pdu[3] = {
        MODBUS_READ_REGS, 0x00U, 0x00U};
    uint8_t request[12];
    uint8_t truncated_request[10];
    const uint32_t request_len =
        _build_tcp_adu(request, 0x1234U, 0x11U, pdu, sizeof(pdu));
    const uint32_t truncated_len = _build_tcp_adu(
        truncated_request, 0x1233U, 0x11U, truncated_pdu,
        sizeof(truncated_pdu));

    ASSERT(modbus_tcp_slave_init(&slave, &config) == 0,
           "initialize TCP slave without root callbacks");
    ASSERT(modbus_slave_node_init(&node, 0x11U, NULL, NULL) == 0 &&
           modbus_tcp_slave_add_node(&slave, &node) == 0,
           "register unimplemented TCP unit");
    _reset_observation();
    ASSERT(modbus_tcp_slave_on_recv(&slave, truncated_request,
                                    truncated_len) == 0 &&
               g_tx_len == 9U && g_tx[0] == 0x12U &&
               g_tx[1] == 0x33U &&
               g_tx[7] == 0x83U &&
               g_tx[8] == MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE,
           "TCP exact length is validated before callback availability");
    _reset_observation();
    ASSERT(modbus_tcp_slave_on_recv(&slave, request, request_len) == 0,
           "process unsupported TCP operation");
    ASSERT(g_tx_len == 9U && g_tx[0] == 0x12U && g_tx[1] == 0x34U &&
           g_tx[4] == 0x00U && g_tx[5] == 0x03U && g_tx[6] == 0x11U &&
           g_tx[7] == 0x83U &&
           g_tx[8] == MODBUS_EXCEPTION_ILLEGAL_FUNCTION,
           "TCP unit returns exact exception 01 ADU");

    PASS("tcp_missing_callback_exception");
    return true;
}

static const test_t tests[] = {
    {"rtu_fc02_official_vector", test_rtu_fc02_official_vector},
    {"rtu_fc04_official_vector", test_rtu_fc04_official_vector},
    {"rtu_fc05_official_vector", test_rtu_fc05_official_vector},
    {"tcp_fc02_roundtrip", test_tcp_fc02_roundtrip},
    {"tcp_fc04_roundtrip", test_tcp_fc04_roundtrip},
    {"tcp_fc05_roundtrip", test_tcp_fc05_roundtrip},
    {"rtu_exception_code_matrix", test_rtu_exception_code_matrix},
    {"tcp_exception_code_matrix", test_tcp_exception_code_matrix},
    {"rtu_missing_callback_exception", test_rtu_missing_callback_exception},
    {"tcp_missing_callback_exception", test_tcp_missing_callback_exception},
};

/// @brief 运行 Modbus 功能码与异常矩阵 SIL 测试表。
/// @return 全部测试通过时返回 0，否则返回 1。
int main(void)
{
    uint32_t pass = 0U;
    uint32_t fail = 0U;
    const uint32_t total = (uint32_t)(sizeof(tests) / sizeof(tests[0]));

    printf("=== modbus function-matrix SIL Tests ===\n");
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
