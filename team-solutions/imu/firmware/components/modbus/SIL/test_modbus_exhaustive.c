/// @file  test_modbus_exhaustive.c
/// @brief 穷尽式的 Modbus 长度、分片、功能码、恢复与隔离测试。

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
#define PASS(name) printf("  PASS: %s\n", (name))

typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

static uint32_t g_send_count;
static uint64_t g_send_bytes;
static uint32_t g_send_last_length;
static uint32_t g_read_count;
static uint16_t g_last_read_addr;
static uint32_t g_write_count;
static struct modbus_message g_last_write;
static bool g_last_write_valid;
static uint32_t g_completion_a;
static uint32_t g_completion_b;
static struct modbus_tcp_master *g_master_a;
static struct modbus_tcp_master *g_master_b;
static uint32_t g_disconnect_count;
static error_t g_disconnect_error;
static bool g_disconnect_observed_stopped;

/// @brief 统计一次生成的响应，但不保留其缓冲区。
/// @param data [in] 调用期内的响应字节。
/// @param len [in] 响应长度，单位字节。
static void _on_send(const void *data, uint32_t len)
{
    (void)data;
    g_send_count++;
    g_send_bytes += len;
    g_send_last_length = len;
}

/// @brief 为每个可读地址提供确定性值。
/// @param message [in,out] 接收数值的调用期读消息。
/// @return 记录该次读操作后返回 0。
static modbus_exception_t _on_read(struct modbus_message *message)
{
    g_read_count++;
    g_last_read_addr = message->addr;
    message->data = (uint16_t)(message->addr + 1U);
    return 0;
}

/// @brief 接受每一次写操作，用于解析器副作用测试。
/// @param message [in] 调用期写消息。
/// @return 记录该次写操作后返回 0。
static modbus_exception_t _on_write(const struct modbus_message *message)
{
    g_write_count++;
    g_last_write = *message;
    g_last_write_valid = true;
    return 0;
}

/// @brief 为两个 TCP 主站分别独立统计完成次数。
/// @param self [in] 其请求已完成的主站。
/// @param error [in] 终态结果，预期为零或一次超时。
static void _on_completion(modbus_tcp_master_t self, error_t error)
{
    (void)error;
    if (self == g_master_a)
    {
        g_completion_a++;
    }
    if (self == g_master_b)
    {
        g_completion_b++;
    }
}

/// @brief 记录一次 TCP 主站的致命停止通知。
/// @param self [in] 已置于停止状态的主站。
/// @param error [in] 致命的流错误。
static void _on_master_disconnect(modbus_tcp_master_t self, error_t error)
{
    g_disconnect_count++;
    g_disconnect_error = error;
    g_disconnect_observed_stopped = self->stopped;
    g_send_last_length = self->rx_length;
}

/// @brief 记录一次 TCP 从站的致命停止通知。
/// @param self [in] 已置于停止状态的从站。
/// @param error [in] 致命的流错误。
static void _on_slave_disconnect(modbus_tcp_slave_t self, error_t error)
{
    g_disconnect_count++;
    g_disconnect_error = error;
    g_disconnect_observed_stopped = self->stopped;
    g_send_last_length = self->rx_length;
}

/// @brief 构建一个精确的 FC03 请求 RTU 帧。
/// @param frame [out] 八字节的请求存储空间。
/// @param id [in] RTU 从站标识符。
/// @return 精确的请求长度，单位字节。
static uint32_t _build_rtu_read(uint8_t frame[8], uint8_t id)
{
    struct modbus_rtu_read_request_wire *request =
        (struct modbus_rtu_read_request_wire *)(void *)frame;

    *request = (struct modbus_rtu_read_request_wire){
        .id = id,
        .cmd = MODBUS_READ_REGS,
        .addr = CPU_TO_BE16(0U),
        .len = CPU_TO_BE16(1U),
        .crc = 0U,
    };

    request->crc = CPU_TO_LE16(modbus_crc(frame, 6U));
    return sizeof(*request);
}

/// @brief 构建一个精确的 FC03 请求 TCP ADU。
/// @param frame [out] 十二字节的请求存储空间。
/// @param transaction_id [in] 事务标识符。
/// @param id [in] 单元标识符。
/// @return 精确的请求长度，单位字节。
static uint32_t _build_tcp_read(uint8_t frame[12], uint16_t transaction_id,
                                 uint8_t id)
{
    struct modbus_tcp_mbap_wire *header =
        (struct modbus_tcp_mbap_wire *)(void *)frame;
    struct modbus_tcp_read_request_wire *request =
        (struct modbus_tcp_read_request_wire *)(void *)
            &frame[MODBUS_TCP_MBAP_SIZE];

    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(transaction_id),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16(
            (uint16_t)(1U + sizeof(struct modbus_tcp_read_request_wire))),
        .unit_id = id,
    };
    *request = (struct modbus_tcp_read_request_wire){
        .function = MODBUS_READ_REGS,
        .address = CPU_TO_BE16(0U),
        .quantity = CPU_TO_BE16(1U),
    };

    return sizeof(*header) + sizeof(*request);
}

/// @brief 构建一个精确的单寄存器 FC03 TCP 响应 ADU。
/// @param frame [out] 十一字节的响应存储空间。
/// @param transaction_id [in] 事务标识符。
/// @param id [in] 单元标识符。
/// @param value [in] 写入响应的寄存器值。
/// @return 精确的响应长度，单位字节。
static uint32_t _build_tcp_read_response(uint8_t frame[11],
                                         uint16_t transaction_id,
                                         uint8_t id, uint16_t value)
{
    struct modbus_tcp_mbap_wire *header =
        (struct modbus_tcp_mbap_wire *)(void *)frame;
    struct modbus_tcp_read_registers_response_wire *response =
        (struct modbus_tcp_read_registers_response_wire *)(void *)
            &frame[MODBUS_TCP_MBAP_SIZE];

    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(transaction_id),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16(5U),
        .unit_id = id,
    };
    response->function = MODBUS_READ_REGS;
    response->byte_count = 2U;
    response->data[0] = CPU_TO_BE16(value);
    return sizeof(*header) + sizeof(*response) + sizeof(response->data[0]);
}

/// @brief 初始化一个 RTU 从站并挂接 Unit ID 1。
/// @param slave [out] 调用方持有的 RTU 从站夹具。
/// @param node [out] 调用方持有的从站节点夹具。
/// @return 当初始化与注册均成功时返回 true。
static bool _setup_rtu_slave(struct modbus_rtu_slave *slave,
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
    if (modbus_slave_node_init(node, 1U, _on_read, _on_write) != 0)
    {
        return false;
    }
    return modbus_rtu_slave_add_node(slave, node) == 0;
}

/// @brief 初始化一个 TCP 从站并挂接 Unit ID 1。
/// @param slave [out] 调用方持有的 TCP 从站夹具。
/// @param node [out] 调用方持有的从站节点夹具。
/// @return 当初始化与注册均成功时返回 true。
static bool _setup_tcp_slave(struct modbus_tcp_slave *slave,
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
    if (modbus_slave_node_init(node, 1U, _on_read, _on_write) != 0)
    {
        return false;
    }
    return modbus_tcp_slave_add_node(slave, node) == 0;
}

/// @brief 扫描从零到容量加一的 RTU 接收长度。
/// @return 当所有长度都保持解析器状态有界时返回 true。
static bool test_rtu_receive_length_range(void)
{
    uint8_t data[MODBUS_RTU_BUFFER_SIZE + 1U] = {0};
    uint8_t valid[8];

    (void)_build_rtu_read(valid, 1U);
    for (uint32_t len = 0U; len <= MODBUS_RTU_BUFFER_SIZE + 1U; len++)
    {
        struct modbus_rtu_slave slave;
        struct modbus_slave node;
        const error_t expected = (len <= MODBUS_RTU_BUFFER_SIZE) ? 0 : EINVAL;

        g_send_count = 0U;
        ASSERT(_setup_rtu_slave(&slave, &node), "RTU length setup");
        ASSERT(modbus_rtu_slave_on_recv(&slave,
                                        (len == 0U) ? NULL : data,
                                        len) == expected,
               "RTU receive length result");
        ASSERT(modbus_rtu_slave_stop(&slave) == 0,
               "RTU reset after arbitrary length");
        ASSERT(_setup_rtu_slave(&slave, &node) &&
                   modbus_rtu_slave_on_recv(&slave, valid, sizeof(valid)) == 0 &&
                   modbus_rtu_slave_on_step(&slave, 1U) == 0,
               "RTU valid recovery after lifecycle reset");
        ASSERT(g_send_count == 1U,
               "RTU arbitrary length cannot block next valid frame");
    }

    PASS("rtu_receive_length_range");
    return true;
}

/// @brief 终止每一个被截断的 RTU 帧，然后校验其合法恢复行为。
/// @return 当每次截断都在下一个合法帧之前复位时返回 true。
static bool test_rtu_every_truncation_point(void)
{
    uint8_t valid[8];

    (void)_build_rtu_read(valid, 1U);
    for (uint32_t cut = 0U; cut < sizeof(valid); cut++)
    {
        struct modbus_rtu_slave slave;
        struct modbus_slave node;

        g_send_count = 0U;
        ASSERT(_setup_rtu_slave(&slave, &node), "RTU truncation setup");
        ASSERT(modbus_rtu_slave_on_recv(&slave,
                                        (cut == 0U) ? NULL : valid,
                                        cut) == 0,
               "RTU truncated prefix accepted");
        ASSERT(modbus_rtu_slave_on_step(&slave, 1U) == 0,
               "RTU truncated frame terminated");
        ASSERT(g_send_count == 0U,
               "RTU truncation has no response or callback effect");
        ASSERT(modbus_rtu_slave_on_recv(&slave, valid, sizeof(valid)) == 0 &&
                   modbus_rtu_slave_on_step(&slave, 1U) == 0,
               "RTU valid frame after truncation");
        ASSERT(g_send_count == 1U,
               "RTU recovers after every truncation point");
    }

    PASS("rtu_every_truncation_point");
    return true;
}

/// @brief 在分块、MBAP 字段与输入规模上遍历 TCP 的两个端点。
/// @return 当所有接受与拒绝的边界行为都正确时返回 true。
static bool test_tcp_length_and_split_ranges(void)
{
    uint8_t valid[12];
    uint8_t response[11];
    uint8_t input[MODBUS_TCP_BUFFER_SIZE + 1U] = {0};
    const uint32_t valid_len = _build_tcp_read(valid, 1U, 1U);
    const struct modbus_tcp_master_config master_config = {
        .interval = 0U,
        .on_send = _on_send,
        .on_completion = _on_completion,
        .on_disconnect = _on_master_disconnect,
    };

    for (uint32_t split = 0U; split <= valid_len; split++)
    {
        struct modbus_tcp_slave slave;
        struct modbus_slave node;

        g_send_count = 0U;
        ASSERT(_setup_tcp_slave(&slave, &node), "TCP split setup");
        ASSERT(modbus_tcp_slave_on_recv(&slave,
                                        (split == 0U) ? NULL : valid,
                                        split) == 0,
               "TCP first split fragment");
        ASSERT(modbus_tcp_slave_on_recv(&slave,
                                        (split == valid_len)
                                            ? NULL
                                            : &valid[split],
                                        valid_len - split) == 0,
               "TCP second split fragment");
        ASSERT(g_send_count == 1U,
               "TCP every split boundary yields one response");
    }

    for (uint32_t split = 0U; split <= sizeof(response); split++)
    {
        struct modbus_tcp_master master;
        uint16_t output = 0U;
        const struct modbus_execute execute = {
            .id = 1U,
            .cmd = MODBUS_READ_REGS,
            .timeout = 1U,
            .addr = 0U,
            .len = 1U,
            .data = &output,
        };
        uint32_t response_len;

        g_send_count = 0U;
        g_completion_a = 0U;
        g_master_a = &master;
        ASSERT(modbus_tcp_master_init(&master, &master_config) == 0 &&
                   modbus_tcp_master_execution(&master, &execute) == 0,
               "TCP master split setup");
        response_len = _build_tcp_read_response(
            response, master.active_transaction_id, 1U, 0x1234U);
        ASSERT(response_len == sizeof(response),
               "TCP master response fixture length");
        ASSERT(modbus_tcp_master_on_recv(&master,
                                         (split == 0U) ? NULL : response,
                                         split) == 0,
               "TCP master first split fragment");
        ASSERT(modbus_tcp_master_on_recv(
                   &master,
                   (split == response_len) ? NULL : &response[split],
                   response_len - split) == 0,
               "TCP master second split fragment");
        ASSERT(g_send_count == 1U && g_completion_a == 1U &&
                   output == 0x1234U,
               "TCP master every split boundary completes once");
    }
    g_master_a = NULL;

    for (uint32_t declared = 0U; declared <= UINT16_MAX; declared++)
    {
        struct modbus_tcp_slave slave;
        struct modbus_slave node;
        const struct modbus_tcp_mbap_wire header = {
            .transaction_id = 0U,
            .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
            .length = CPU_TO_BE16((uint16_t)declared),
            .unit_id = 1U,
        };
        const error_t expected =
            ((declared >= 2U) &&
             (declared <= (MODBUS_TCP_MAX_PDU_SIZE + 1U)))
                ? 0
                : EINVAL;

        g_send_count = 0U;
        g_disconnect_count = 0U;
        g_disconnect_error = 0;
        ASSERT(_setup_tcp_slave(&slave, &node), "TCP MBAP length setup");
        ASSERT(modbus_tcp_slave_on_recv(&slave, &header, sizeof(header)) ==
                   expected,
               "TCP MBAP declared length input");
        ASSERT(g_send_count == 0U,
               "header-only MBAP length has no side effect");
        ASSERT(g_disconnect_count == ((expected == EINVAL) ? 1U : 0U) &&
                   ((expected != EINVAL) ||
                    (g_disconnect_error == EINVAL)),
               "invalid MBAP length disconnects exactly once");
        ASSERT((slave.stopped ||
                (modbus_tcp_slave_stop(&slave) == 0)) &&
                   _setup_tcp_slave(&slave, &node),
               "connection reinitialization clears every MBAP length");
        ASSERT(modbus_tcp_slave_on_recv(&slave, valid, valid_len) == 0,
               "valid TCP frame after MBAP length reinitialization");
        ASSERT(g_send_count == 1U,
               "TCP MBAP length range recovers after reset");

        {
            struct modbus_tcp_master master;

            g_send_count = 0U;
            g_disconnect_count = 0U;
            g_disconnect_error = 0;
            ASSERT(modbus_tcp_master_init(&master, &master_config) == 0,
                   "TCP master MBAP length setup");
            ASSERT(modbus_tcp_master_on_recv(&master, &header,
                                             sizeof(header)) == expected,
                   "TCP master MBAP declared length input");
            ASSERT(g_send_count == 0U &&
                       master.stopped == (expected == EINVAL) &&
                       g_disconnect_count ==
                           ((expected == EINVAL) ? 1U : 0U) &&
                       ((expected != EINVAL) ||
                        (g_disconnect_error == EINVAL)),
                   "idle master rejects every invalid MBAP length exactly once");
        }
    }

    for (uint32_t protocol_id = 0U; protocol_id <= UINT16_MAX;
         protocol_id++)
    {
        struct modbus_tcp_slave slave;
        struct modbus_slave node;
        const struct modbus_tcp_mbap_wire header = {
            .transaction_id = 0U,
            .protocol_id = CPU_TO_BE16((uint16_t)protocol_id),
            .length = CPU_TO_BE16(6U),
            .unit_id = 1U,
        };
        const error_t expected =
            (protocol_id == MODBUS_TCP_PROTOCOL_ID) ? 0 : EINVAL;

        g_send_count = 0U;
        g_disconnect_count = 0U;
        g_disconnect_error = 0;
        ASSERT(_setup_tcp_slave(&slave, &node), "TCP protocol ID setup");
        ASSERT(modbus_tcp_slave_on_recv(&slave, &header, sizeof(header)) ==
                   expected,
               "TCP protocol ID range result");
        ASSERT(g_send_count == 0U &&
                   g_disconnect_count == ((expected == EINVAL) ? 1U : 0U) &&
                   ((expected != EINVAL) ||
                    (g_disconnect_error == EINVAL)),
               "invalid protocol ID disconnects exactly once");

        {
            struct modbus_tcp_master master;

            g_send_count = 0U;
            g_disconnect_count = 0U;
            g_disconnect_error = 0;
            ASSERT(modbus_tcp_master_init(&master, &master_config) == 0,
                   "TCP master protocol ID setup");
            ASSERT(modbus_tcp_master_on_recv(&master, &header,
                                             sizeof(header)) == expected,
                   "TCP master protocol ID range result");
            ASSERT(g_send_count == 0U &&
                       master.stopped == (expected == EINVAL) &&
                       g_disconnect_count ==
                           ((expected == EINVAL) ? 1U : 0U) &&
                       ((expected != EINVAL) ||
                        (g_disconnect_error == EINVAL)),
                   "idle master rejects every invalid protocol ID exactly once");
        }
    }

    for (uint32_t len = 0U; len <= MODBUS_TCP_BUFFER_SIZE + 1U; len++)
    {
        struct modbus_tcp_slave slave;
        struct modbus_slave node;
        const error_t expected =
            (len < MODBUS_TCP_MBAP_SIZE) ? 0 : EINVAL;

        g_send_count = 0U;
        g_disconnect_count = 0U;
        g_disconnect_error = 0;
        ASSERT(_setup_tcp_slave(&slave, &node), "TCP input length setup");
        ASSERT(modbus_tcp_slave_on_recv(&slave,
                                        (len == 0U) ? NULL : input,
                                        len) == expected,
               "TCP input length result");
        ASSERT(slave.rx_length <= MODBUS_TCP_BUFFER_SIZE,
               "TCP input range remains bounded");
        ASSERT(g_disconnect_count == ((expected == EINVAL) ? 1U : 0U),
               "fatal arbitrary input disconnects exactly once");
        ASSERT((slave.stopped ||
                (modbus_tcp_slave_stop(&slave) == 0)) &&
                   _setup_tcp_slave(&slave, &node) &&
                   modbus_tcp_slave_on_recv(&slave, valid, valid_len) == 0,
               "TCP valid recovery after connection reinitialization");
        ASSERT(g_send_count == 1U,
               "TCP arbitrary input cannot block valid recovery");

        {
            struct modbus_tcp_master master;

            g_send_count = 0U;
            g_disconnect_count = 0U;
            g_disconnect_error = 0;
            ASSERT(modbus_tcp_master_init(&master, &master_config) == 0,
                   "TCP master input length setup");
            ASSERT(modbus_tcp_master_on_recv(&master,
                                             (len == 0U) ? NULL : input,
                                             len) == expected,
                   "TCP master input length result");
            ASSERT(master.rx_length <= MODBUS_TCP_BUFFER_SIZE &&
                       master.stopped == (expected == EINVAL) &&
                       g_disconnect_count ==
                           ((expected == EINVAL) ? 1U : 0U) &&
                       ((expected != EINVAL) ||
                        (g_disconnect_error == EINVAL)),
                   "idle master input range stays bounded and disconnects once");
        }
    }

    PASS("tcp_length_and_split_ranges");
    return true;
}

/// @brief 遍历每一个异常字节与每一个不支持的功能码字节。
/// @return 当协议码分类与规范一致时返回 true。
static bool test_protocol_code_ranges(void)
{
    static const uint8_t supported[] = {
        MODBUS_READ_COIL, MODBUS_READ_INPUT_COIL, MODBUS_READ_REGS,
        MODBUS_READ_INPUT_REGS, MODBUS_WRITE_SINGLE_COIL,
        MODBUS_WRITE_SINGLE_REG, MODBUS_WRITE_MUL_COILS,
        MODBUS_WRITE_MUL_REGS,         MODBUS_READ_WRITE_REGS};

    for (uint32_t code = 0U; code <= UINT8_MAX; code++)
    {
        error_t expected = EINVAL;

        switch ((modbus_exception_t)code)
        {
        case MODBUS_EXCEPTION_ILLEGAL_FUNCTION:
            expected = ENOTSUP;
            break;
        case MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS:
        case MODBUS_EXCEPTION_MEMORY_PARITY_ERROR:
            expected = EFAULT;
            break;
        case MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE:
            expected = EINVAL;
            break;
        case MODBUS_EXCEPTION_SLAVE_DEVICE_FAILURE:
            expected = ENODEV;
            break;
        case MODBUS_EXCEPTION_ACKNOWLEDGE:
        case MODBUS_EXCEPTION_SLAVE_DEVICE_BUSY:
            expected = EBUSY;
            break;
        case MODBUS_EXCEPTION_GATEWAY_PATH_UNAVAILABLE:
        case MODBUS_EXCEPTION_GATEWAY_TARGET_FAILED:
            expected = ENODEV;
            break;
        default:
            break;
        }
        ASSERT(modbus_exception_to_errno((uint8_t)code) == expected,
               "exception byte range mapping");
    }

    for (uint32_t command = 0U; command <= UINT8_MAX; command++)
    {
        struct modbus_rtu_slave slave;
        struct modbus_slave node;
        struct modbus_rtu_read_request_wire frame = {
            .id = 1U,
            .cmd = (uint8_t)command,
            .addr = CPU_TO_BE16(0U),
            .len = CPU_TO_BE16(1U),
            .crc = 0U,
        };
        bool is_supported = false;
        uint8_t expected_function = (uint8_t)command;

        for (uint32_t i = 0U; i < sizeof(supported); i++)
        {
            if (command == supported[i])
            {
                is_supported = true;
                break;
            }
        }
        if (is_supported)
        {
            continue;
        }

        frame.crc = CPU_TO_LE16(modbus_crc(&frame, 6U));
        U8_SET_FIELD(expected_function, 0U, 1U, 1U);
        g_send_count = 0U;
        ASSERT(_setup_rtu_slave(&slave, &node), "function range setup");
        ASSERT(modbus_rtu_slave_on_recv(&slave, &frame, sizeof(frame)) == 0 &&
                   modbus_rtu_slave_on_step(&slave, 1U) == 0,
               "unsupported function input");
        ASSERT((g_send_count == 1U) &&
                   (slave.buffer.bytes[1] == expected_function) &&
                   (slave.buffer.bytes[2] == MODBUS_EXCEPTION_ILLEGAL_FUNCTION),
               "unsupported function returns exception 01");
    }

    PASS("protocol_code_ranges");
    return true;
}

/// @brief 证明 RTU 与 TCP 实例各自保持独立的运行时状态。
/// @return 当一个实例无法完成或复位另一个实例时返回 true。
static bool test_multi_instance_isolation(void)
{
    struct modbus_rtu_slave rtu_a;
    struct modbus_rtu_slave rtu_b;
    struct modbus_slave node_a;
    struct modbus_slave node_b;
    struct modbus_tcp_master tcp_a;
    struct modbus_tcp_master tcp_b;
    uint8_t frame[8];
    uint16_t data_a = 0U;
    uint16_t data_b = 0U;
    const struct modbus_tcp_master_config config = {
        .interval = 0U,
        .on_send = _on_send,
        .on_completion = _on_completion,
        .on_disconnect = _on_master_disconnect,
    };
    struct modbus_execute execute_a = {
        .id = 1U, .cmd = MODBUS_READ_REGS, .timeout = 2U,
        .addr = 0U, .len = 1U, .data = &data_a,
    };
    struct modbus_execute execute_b = execute_a;

    execute_b.id = 2U;
    execute_b.data = &data_b;
    (void)_build_rtu_read(frame, 1U);
    g_send_count = 0U;
    ASSERT(_setup_rtu_slave(&rtu_a, &node_a) &&
               _setup_rtu_slave(&rtu_b, &node_b),
           "two RTU slave instances");
    ASSERT(modbus_rtu_slave_on_recv(&rtu_a, frame, 3U) == 0,
           "partial frame in RTU A");
    ASSERT(modbus_rtu_slave_on_recv(&rtu_b, frame, sizeof(frame)) == 0 &&
               modbus_rtu_slave_on_step(&rtu_b, 1U) == 0,
           "complete frame in RTU B");
    ASSERT((rtu_a.length == 3U) && (rtu_b.length == 0U) &&
               (g_send_count == 1U),
           "RTU instance B does not alter A");

    ASSERT(modbus_tcp_master_init(&tcp_a, &config) == 0 &&
               modbus_tcp_master_init(&tcp_b, &config) == 0,
           "two TCP master instances");
    g_master_a = &tcp_a;
    g_master_b = &tcp_b;
    g_completion_a = 0U;
    g_completion_b = 0U;
    ASSERT(modbus_tcp_master_execution(&tcp_a, &execute_a) == 0 &&
               modbus_tcp_master_execution(&tcp_b, &execute_b) == 0,
           "start independent TCP requests");
    ASSERT(tcp_a.has_execute && tcp_b.has_execute &&
               (tcp_a.active_transaction_id == 1U) &&
               (tcp_b.active_transaction_id == 1U),
           "TCP transaction identity is per instance");
    ASSERT(modbus_tcp_master_on_step(&tcp_a, 2U) == 0,
           "expire only TCP A");
    ASSERT(!tcp_a.has_execute && tcp_b.has_execute &&
               (g_completion_a == 1U) && (g_completion_b == 0U),
           "TCP A timeout cannot complete TCP B");

    PASS("multi_instance_isolation");
    return true;
}

static const test_t tests[] = {
    {"rtu_receive_length_range", test_rtu_receive_length_range},
    {"rtu_every_truncation_point", test_rtu_every_truncation_point},
    {"tcp_length_and_split_ranges", test_tcp_length_and_split_ranges},
    {"protocol_code_ranges", test_protocol_code_ranges},
    {"multi_instance_isolation", test_multi_instance_isolation},
};

/// @brief 运行穷尽式 Modbus SIL 测试表。
/// @return 全部测试通过时返回 0，否则返回 1。
int main(void)
{
    uint32_t pass = 0U;
    uint32_t fail = 0U;
    const uint32_t total = (uint32_t)(sizeof(tests) / sizeof(tests[0]));

    printf("=== modbus exhaustive SIL Tests ===\n");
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
