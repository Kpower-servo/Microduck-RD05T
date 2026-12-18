/// @file  test_main.c
/// @brief Modbus RTU 组件 SIL 测试。
#include <stdio.h>
#include <string.h>
#include "compat.h"
#include "base.h"
#include "modbus.h"
#include "modbus_rtu.h"
#include "modbus_rtu_slave.h"
#include "modbus_rtu_master.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while (0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

static struct modbus_rtu_slave g_slave;
static struct modbus_slave g_node;
static uint16_t g_regs[16];
static uint32_t g_tx_count;
static uint32_t g_tx_bytes;
static uint32_t g_tx_last_length;
static uint32_t g_write_count;
static struct modbus_rtu_master g_master;
static uint32_t g_master_tx_count;
static uint32_t g_master_tx_bytes;
static uint32_t g_master_tx_last_length;
static uint32_t g_master_completion_count;
static error_t g_master_last_error;
static bool g_master_reenter;
static error_t g_master_reentry_result;
static uint16_t g_master_reentry_data;
static struct modbus_execute g_master_reentry_execute;

/// @brief 从 RTU 测试寄存器组中读取一个寄存器。
/// @param message [in,out] 接收寄存器值的调用期消息。
/// @return 地址已映射时返回 0，超出测试寄存器组时返回 `ENOENT`。
static modbus_exception_t _on_read(struct modbus_message *message)
{
    if ((message != NULL) && (message->addr < 16U))
    {
        message->data = g_regs[message->addr];
        return 0;
    }
    return MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
}

/// @brief 向 RTU 测试寄存器组写入一个寄存器。
/// @param message [in] 携带寄存器值的调用期消息。
/// @return 地址已映射时返回 0，超出测试寄存器组时返回 `MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS`。
static modbus_exception_t _on_write(const struct modbus_message *message)
{
    if ((message != NULL) && (message->addr < 16U))
    {
        g_regs[message->addr] = message->data;
        g_write_count++;
        return 0;
    }
    return MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
}

/// @brief 记录一次同步的 RTU 从站发送。
/// @param data [in] 调用期内的帧字节；仅当长度为 0 时才允许为 NULL。
/// @param len [in] 已发送帧的长度，单位字节。
static void _on_tx(const void *data, uint32_t len)
{
    (void)data;
    g_tx_count++;
    g_tx_bytes += len;
    g_tx_last_length = len;
}

/// @brief 记录一次同步的 RTU 主站发送。
/// @param data [in] 调用期内的帧字节；仅当长度为 0 时才允许为 NULL。
/// @param len [in] 已发送帧的长度，单位字节。
static void _on_master_tx(const void *data, uint32_t len)
{
    (void)data;
    g_master_tx_count++;
    g_master_tx_bytes += len;
    g_master_tx_last_length = len;
}

/// @brief 记录一次 RTU 主站完成，并可选地发起下一个请求。
/// @param self [in,out] 正在完成当前事务的主站。
/// @param error [in] 终态事务结果。
static void _on_master_completion(modbus_rtu_master_t self, error_t error)
{
    g_master_completion_count++;
    g_master_last_error = error;
    if (g_master_reenter)
    {
        g_master_reenter = false;
        g_master_reentry_result =
            modbus_rtu_master_execution(self, &g_master_reentry_execute);
    }
}

/// @brief 复位并初始化共享的 RTU 主站夹具。
static void _setup_master(void)
{
    struct modbus_rtu_master_config config = {
        .interval = 10U,
        .on_send = _on_master_tx,
        .on_completion = _on_master_completion,
    };

    g_master_tx_count = 0U;
    g_master_tx_bytes = 0U;
    g_master_tx_last_length = 0U;
    g_master_completion_count = 0U;
    g_master_last_error = ENODEV;
    g_master_reenter = false;
    g_master_reentry_result = ENODEV;
    g_master_reentry_data = 0U;
    g_master_reentry_execute = (struct modbus_execute){
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 50U,
        .addr = 1U,
        .len = 1U,
        .data = &g_master_reentry_data,
    };
    (void)modbus_rtu_master_init(&g_master, &config);
}

/// @brief 复位并初始化共享的 RTU 从站夹具。
static void _setup(void)
{
    const struct modbus_rtu_slave_config config = {
        .interval = 10U,
        .on_send = _on_tx,
        .on_read = _on_read,
        .on_write = _on_write,
    };

    (void)memset(g_regs, 0, sizeof(g_regs));
    g_tx_count = 0U;
    g_tx_bytes = 0U;
    g_tx_last_length = 0U;
    g_write_count = 0U;
    (void)modbus_rtu_slave_init(&g_slave, &config);
    (void)modbus_slave_node_init(&g_node, 1U, _on_read, _on_write);
    (void)modbus_rtu_slave_add_node(&g_slave, &g_node);
}

/*==========================================================================
 * 初始化
 *==========================================================================*/
/// @brief 校验 RTU 初始化拒绝无效的强制配置。
/// @return 当所有初始化断言都通过时返回 true，否则返回 false。
static bool test_init(void)
{
    struct modbus_rtu_master_config master_config = {
        .interval = 0U,
        .on_send = _on_master_tx,
        .on_completion = _on_master_completion,
    };
    struct modbus_rtu_slave_config slave_config = {
        .interval = 0U,
        .on_send = _on_tx,
        .on_read = _on_read,
        .on_write = _on_write,
    };

    _setup();
    ASSERT(modbus_rtu_master_init(&g_master, &master_config) == EINVAL,
           "master rejects zero frame interval");
    ASSERT(modbus_rtu_slave_init(&g_slave, &slave_config) == EINVAL,
           "slave rejects zero frame interval");
    master_config.interval = 1U;
    master_config.on_send = NULL;
    ASSERT(modbus_rtu_master_init(&g_master, &master_config) == EINVAL,
           "master rejects missing send callback");
    PASS("init");
    return true;
}

/*==========================================================================
 * CRC
 *==========================================================================*/
/// @brief 用有代表性的帧校验 RTU CRC 实现。
/// @return 当所有 CRC 断言都通过时返回 true，否则返回 false。
static bool test_crc(void)
{
    uint8_t f[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A};
    uint16_t c1 = modbus_crc(f, sizeof(f));
    ASSERT(c1 != 0, "CRC != 0");
    ASSERT(modbus_crc(f, sizeof(f)) == c1, "consistent");
    uint8_t f2[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0B};
    ASSERT(modbus_crc(f2, sizeof(f2)) != c1, "different data");
    ASSERT(modbus_crc(NULL, 0) == 0xFFFFU, "empty init value");
    uint8_t s = 0x01;
    ASSERT(modbus_crc(&s, 1) != 0, "single byte");
    PASS("crc");
    return true;
}

/*==========================================================================
 * CRC 错误
 *==========================================================================*/
/// @brief 拒绝 CRC 非法的 RTU 请求，且不发送响应。
/// @return 当畸形帧没有可观测影响时返回 true。
static bool test_crc_error(void)
{
    _setup();
    uint8_t bad[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x01, 0xFF, 0xFF};
    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, bad, sizeof(bad));
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count == 0, "bad CRC no response");

    uint8_t zeros[8] = {0};
    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, zeros, sizeof(zeros));
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count == 0, "zeros no response");

    uint8_t ones[8];
    memset(ones, 0xFF, 8);
    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, ones, sizeof(ones));
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count == 0, "0xFF no response");

    PASS("crc_error");
    return true;
}

/*==========================================================================
 * 噪声数据
 *==========================================================================*/
/// @brief 喂入任意 RTU 字节并校验解析器行为有界。
/// @return 当任意输入都被拒绝且不产生非法响应时返回 true。
static bool test_garbage(void)
{
    _setup();
    uint8_t g1[] = {0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE, 0xBA, 0xBE};
    uint8_t g2[] = {0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF};
    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, g1, sizeof(g1));
    modbus_rtu_slave_on_step(&g_slave, 20);
    modbus_rtu_slave_on_recv(&g_slave, g2, sizeof(g2));
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count == 0, "garbage no response");

    PASS("garbage");
    return true;
}

/*==========================================================================
 * 超长、空帧与单字节帧
 *==========================================================================*/
/// @brief 检验最小长度与被截断的 RTU 帧边界。
/// @return 当所有边界帧断言都通过时返回 true，否则返回 false。
static bool test_edge_frames(void)
{
    _setup();
    uint8_t long_f[264];
    memset(long_f, 0, sizeof(long_f));
    long_f[0] = 0x01; long_f[1] = 0x03;
    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, long_f, sizeof(long_f));
    modbus_rtu_slave_on_step(&g_slave, 20);

    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, NULL, 0);
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count == 0, "empty no response");

    uint8_t single = 0x01;
    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, &single, 1);
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count == 0, "single no response");

    PASS("edge_frames");
    return true;
}

/*==========================================================================
 * 合法读请求
 *==========================================================================*/
/// @brief 处理一个合法的 RTU 读寄存器请求。
/// @return 当从站发出预期响应时返回 true。
static bool test_read_valid(void)
{
    _setup();
    g_regs[0] = 0x1234;
    g_regs[1] = 0x5678;
    uint8_t req[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00};
    ((struct modbus_rtu_crc_wire *)(void *)&req[sizeof(req) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(req, (uint16_t)(sizeof(req) - 2U)));

    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, req, 8);
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count >= 1, "should respond");

    PASS("read_valid");
    return true;
}

/*==========================================================================
 * 合法写请求
 *==========================================================================*/
/// @brief 处理一个合法的 RTU 单寄存器写请求。
/// @return 当寄存器与响应的观测结果吻合时返回 true。
static bool test_write_valid(void)
{
    _setup();
    g_regs[5] = 0;
    uint8_t req[] = {0x01, 0x06, 0x00, 0x05, 0xAB, 0xCD, 0x00, 0x00};
    ((struct modbus_rtu_crc_wire *)(void *)&req[sizeof(req) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(req, (uint16_t)(sizeof(req) - 2U)));

    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, req, 8);
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_regs[5] == 0xABCD, "written");
    ASSERT(g_tx_count >= 1, "should ack");

    PASS("write_valid");
    return true;
}

/*==========================================================================
 * 越界地址
 *==========================================================================*/
/// @brief 拒绝超出已映射地址范围的 RTU 请求。
/// @return 当从站发出预期的异常响应时返回 true。
static bool test_out_of_range(void)
{
    _setup();
    uint8_t req[] = {0x01, 0x03, 0x00, 0x10, 0x00, 0x01, 0x00, 0x00};
    ((struct modbus_rtu_crc_wire *)(void *)&req[sizeof(req) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(req, (uint16_t)(sizeof(req) - 2U)));

    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, req, 8);
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count >= 1, "should error response");

    PASS("out_of_range");
    return true;
}

/*==========================================================================
 * 边界：最大读取数量
 *==========================================================================*/
/// @brief 检验 RTU 读寄存器的最大数量。
/// @return 当最大请求被安全处理时返回 true。
static bool test_max_read_regs(void)
{
    _setup();
    for (uint32_t i = 0; i < 125; i++)
        g_regs[i % 16] = (uint16_t)i;

    uint8_t req[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x7D, 0x00, 0x00};
    ((struct modbus_rtu_crc_wire *)(void *)&req[sizeof(req) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(req, (uint16_t)(sizeof(req) - 2U)));

    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, req, 8);
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count >= 1, "max read response");

    PASS("max_read_regs");
    return true;
}

/*==========================================================================
 * 边界：读取零个寄存器必须返回错误
 *==========================================================================*/
/// @brief 拒绝数量为零的 RTU 读寄存器请求。
/// @return 当从站发出预期异常时返回 true。
static bool test_zero_read(void)
{
    _setup();
    uint8_t req[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    ((struct modbus_rtu_crc_wire *)(void *)&req[sizeof(req) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(req, (uint16_t)(sizeof(req) - 2U)));

    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, req, 8);
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count >= 1, "should error response");

    PASS("zero_read");
    return true;
}

/*==========================================================================
 * 未知功能码
 *==========================================================================*/
/// @brief 对未知的 RTU 功能码返回 Illegal Function。
/// @return 当异常响应被发出时返回 true。
static bool test_unknown_function(void)
{
    _setup();
    uint8_t req[] = {0x01, 0x50, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00};
    ((struct modbus_rtu_crc_wire *)(void *)&req[sizeof(req) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(req, (uint16_t)(sizeof(req) - 2U)));

    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, req, 8);
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count >= 1, "should exception response");

    PASS("unknown_function");
    return true;
}

/*==========================================================================
 * 广播写不得收到响应
 *==========================================================================*/
/// @brief 执行一次 RTU 广播写，且不发送任何响应。
/// @return 当写操作恰好发生一次且全程静默时返回 true。
static bool test_broadcast_no_response(void)
{
    _setup();
    uint8_t req[] = {0x00, 0x06, 0x00, 0x05, 0xAB, 0xCD, 0x00, 0x00};
    ((struct modbus_rtu_crc_wire *)(void *)&req[sizeof(req) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(req, (uint16_t)(sizeof(req) - 2U)));

    g_tx_count = 0;
    modbus_rtu_slave_on_recv(&g_slave, req, 8);
    modbus_rtu_slave_on_step(&g_slave, 20);
    ASSERT(g_tx_count == 0, "broadcast no response");
    ASSERT(g_regs[5] == 0xABCD, "broadcast executed");

    PASS("broadcast_no_response");
    return true;
}

/// @brief 检验调用方持有的 Modbus 从站节点注册表生命周期。
/// @return 当添加、查找、移除与归属断言全部通过时返回 true。
static bool test_node_registry_lifecycle(void)
{
    struct modbus_slave_root root;
    struct modbus_slave first;
    struct modbus_slave second;

    ASSERT(modbus_slave_root_init(&root, NULL, NULL) == 0,
           "root initialized");
    ASSERT(modbus_slave_node_init(&first, 1U, _on_read, _on_write) == 0 &&
           modbus_slave_node_init(&second, 2U, _on_read, _on_write) == 0,
           "nodes initialized");
    ASSERT(modbus_slave_add_node(&root, &first) == 0 &&
           modbus_slave_add_node(&root, &second) == 0,
           "nodes added");
    ASSERT(modbus_slave_find_node(&root, 1U) == &first &&
           modbus_slave_find_node(&root, 2U) == &second,
           "nodes found");

    ASSERT(modbus_slave_remove_node(&root, 1U) == 0,
           "first node removed");
    ASSERT(first.next == NULL,
           "removed node no longer links into registry");
    ASSERT(modbus_slave_find_node(&root, 1U) == NULL &&
           modbus_slave_find_node(&root, 2U) == &second,
           "remaining registry is intact");
    ASSERT(modbus_slave_add_node(&root, &first) == 0 &&
           modbus_slave_find_node(&root, 1U) == &first,
           "removed node can be reused");

    PASS("node_registry_lifecycle");
    return true;
}

/// @brief 校验 RTU 多写的精确长度与字节数校验。
/// @return 当非法请求不会导致部分写入时返回 true。
static bool test_multi_write_exact_length_and_count(void)
{
    uint8_t request[] = {
        0x01U, MODBUS_WRITE_MUL_COILS,
        0x00U, 0x00U,
        0x00U, 0x01U,
        0x02U,
        0x01U, 0x00U,
        0x00U, 0x00U
    };
    _setup();
    ((struct modbus_rtu_crc_wire *)(void *)&request[sizeof(request) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(request,
                              (uint16_t)(sizeof(request) - 2U)));
    ASSERT(modbus_rtu_slave_on_recv(&g_slave, request, sizeof(request)) == 0, "receive");
    ASSERT(modbus_rtu_slave_on_step(&g_slave, 20U) == 0, "frame end");
    ASSERT(g_write_count == 0U, "wrong byte count causes no write");
    ASSERT(g_tx_count == 1U, "unicast error response");

    PASS("multi_write_exact_length_and_count");
    return true;
}

/// @brief 拒绝地址与数量组合溢出的 RTU 请求。
/// @return 当溢出的请求发出预期异常时返回 true。
static bool test_address_range_overflow(void)
{
    uint8_t request[] = {
        0x01U, MODBUS_WRITE_MUL_COILS,
        0xFFU, 0xFFU,
        0x00U, 0x02U,
        0x01U,
        0x03U,
        0x00U, 0x00U
    };
    _setup();
    ((struct modbus_rtu_crc_wire *)(void *)&request[sizeof(request) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(request,
                              (uint16_t)(sizeof(request) - 2U)));
    ASSERT(modbus_rtu_slave_on_recv(&g_slave, request, sizeof(request)) == 0, "receive");
    ASSERT(modbus_rtu_slave_on_step(&g_slave, 20U) == 0, "frame end");
    ASSERT(g_write_count == 0U, "overflowing range causes no write");
    ASSERT(g_tx_count == 1U, "overflowing range gets exception");

    PASS("address_range_overflow");
    return true;
}

/// @brief 校验零超时下的忙行为以及受支持的完成重入。
/// @return 当完成恰好发生一次且重入成功时返回 true。
static bool test_master_zero_timeout_busy_and_reentry(void)
{
    uint16_t output = 0U;
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 0U,
        .addr = 0U,
        .len = 1U,
        .data = &output,
    };
    uint8_t response[] = {
        0x01U, MODBUS_READ_REGS, 0x02U, 0x12U, 0x34U, 0x00U, 0x00U};

    _setup_master();
    {
        struct modbus_execute invalid = execute;
        invalid.addr = 0xFFFFU;
        invalid.len = 2U;
        ASSERT(modbus_rtu_master_execution(&g_master, &invalid) == EINVAL,
               "overflowing address range rejected locally");
        ASSERT(g_master_tx_count == 0U, "invalid range emits no request");
    }
    ASSERT(modbus_rtu_master_execution(&g_master, &execute) == 0,
           "zero-timeout request started");
    ASSERT(g_master.has_execute, "zero-timeout request remains active");
    ASSERT(modbus_rtu_master_execution(&g_master, &execute) == EBUSY,
           "active zero-timeout request cannot be overwritten");

    ((struct modbus_rtu_crc_wire *)(void *)&response[sizeof(response) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(response,
                              (uint16_t)(sizeof(response) - 2U)));
    ASSERT(modbus_rtu_master_on_recv(&g_master, response, sizeof(response)) == 0,
           "zero-timeout request accepts response bytes");

    g_master_reenter = true;
    ASSERT(modbus_rtu_master_on_step(&g_master, 10U) == 0,
           "RTU frame interval completed");
    ASSERT(g_master_completion_count == 1U && g_master_last_error == 0,
           "first transaction completed once");
    ASSERT(output == 0x1234U, "response data decoded");
    ASSERT(g_master_reentry_result == 0,
           "completion callback can start next transaction");
    ASSERT(g_master.has_execute && g_master_tx_count == 2U,
           "reentrant transaction remains active after callback");

    (void)modbus_rtu_master_stop(&g_master);
    PASS("master_zero_timeout_busy_and_reentry");
    return true;
}

/// @brief 在匹配之前忽略来自无关从站的 RTU 响应。
/// @return 当只有关联的响应才会完成该请求时返回 true。
static bool test_master_ignores_other_slave(void)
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
    uint8_t response[] = {
        0x02U, MODBUS_READ_REGS, 0x02U, 0xBEU, 0xEFU, 0x00U, 0x00U};
    _setup_master();
    ASSERT(modbus_rtu_master_execution(&g_master, &execute) == 0,
           "request started");
    ((struct modbus_rtu_crc_wire *)(void *)&response[sizeof(response) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(response,
                              (uint16_t)(sizeof(response) - 2U)));
    ASSERT(modbus_rtu_master_on_recv(&g_master, response, sizeof(response)) == 0,
           "other slave frame received");
    ASSERT(modbus_rtu_master_on_step(&g_master, 10U) == 0,
           "other slave frame delimited");
    ASSERT(g_master_completion_count == 0U && g_master.has_execute,
           "other slave frame ignored without ending request");
    ASSERT(output == 0U, "other slave frame leaves output untouched");

    response[0] = 0x01U;
    ((struct modbus_rtu_crc_wire *)(void *)&response[sizeof(response) - 2U])->crc =
        CPU_TO_LE16(modbus_crc(response,
                              (uint16_t)(sizeof(response) - 2U)));
    ASSERT(modbus_rtu_master_on_recv(&g_master, response, sizeof(response)) == 0,
           "matching frame received");
    ASSERT(modbus_rtu_master_on_step(&g_master, 10U) == 0,
           "matching frame delimited");
    ASSERT(g_master_completion_count == 1U && g_master_last_error == 0,
           "matching frame completes once");
    ASSERT(output == 0xBEEFU, "matching frame populates output");

    PASS("master_ignores_other_slave");
    return true;
}

/// @brief 在不发生无符号加法回绕的前提下拒绝超长的接收长度。
/// @return 当主站与从站都回到文档所述状态时返回 true。
static bool test_receive_length_addition_cannot_wrap(void)
{
    uint8_t byte = 0x01U;
    uint16_t output = 0U;
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 100U,
        .addr = 0U,
        .len = 1U,
        .data = &output,
    };

    _setup();
    ASSERT(modbus_rtu_slave_on_recv(&g_slave, &byte, 1U) == 0,
           "slave accepts initial byte");
    ASSERT(modbus_rtu_slave_on_recv(&g_slave, &byte, UINT32_MAX) == EINVAL,
           "slave rejects wrapped receive length");
    ASSERT(g_slave.length == 0U && g_slave.interval == 0U,
           "slave recovers after oversized receive");

    _setup_master();
    ASSERT(modbus_rtu_master_execution(&g_master, &execute) == 0,
           "master request started");
    ASSERT(modbus_rtu_master_on_recv(&g_master, &byte, 1U) == 0,
           "master accepts initial byte");
    ASSERT(modbus_rtu_master_on_recv(&g_master, &byte, UINT32_MAX) == EMSGSIZE,
           "master rejects wrapped receive length");
    ASSERT(!g_master.has_execute && g_master_completion_count == 1U &&
           g_master_last_error == EMSGSIZE,
           "overflow completes immediately regardless of timeout");
    ASSERT(modbus_rtu_master_on_step(&g_master, 100U) == 0 &&
           g_master_completion_count == 1U,
           "completed overflow is not reported twice");

    execute.timeout = 0U;
    ASSERT(modbus_rtu_master_execution(&g_master, &execute) == 0,
           "zero-timeout request started");
    ASSERT(modbus_rtu_master_on_recv(&g_master, &byte, UINT32_MAX) == EMSGSIZE,
           "zero-timeout overflow rejected");
    ASSERT(!g_master.has_execute && g_master_completion_count == 2U &&
           g_master_last_error == EMSGSIZE,
           "zero-timeout overflow completes immediately");
    ASSERT(modbus_rtu_master_on_step(&g_master, 100U) == 0 &&
           g_master_completion_count == 2U,
           "immediate overflow completion is not reported twice");

    PASS("receive_length_addition_cannot_wrap");
    return true;
}

/*==========================================================================
 * 测试注册
 *==========================================================================*/
static const test_t tests[] = {
    {"init",                  test_init},
    {"node_registry_lifecycle", test_node_registry_lifecycle},
    {"crc",                   test_crc},
    {"crc_error",             test_crc_error},
    {"garbage",               test_garbage},
    {"edge_frames",           test_edge_frames},
    {"read_valid",            test_read_valid},
    {"write_valid",           test_write_valid},
    {"out_of_range",          test_out_of_range},
    {"max_read_regs",         test_max_read_regs},
    {"zero_read",             test_zero_read},
    {"unknown_function",      test_unknown_function},
    {"broadcast_no_response", test_broadcast_no_response},
    {"multi_write_exact_length_and_count", test_multi_write_exact_length_and_count},
    {"address_range_overflow", test_address_range_overflow},
    {"master_zero_timeout_busy_and_reentry", test_master_zero_timeout_busy_and_reentry},
    {"master_ignores_other_slave", test_master_ignores_other_slave},
    {"receive_length_addition_cannot_wrap", test_receive_length_addition_cannot_wrap},
};

/// @brief 运行 Modbus RTU SIL 测试表。
/// @return 全部测试通过时返回 0，否则返回 1。
int main(void)
{
    uint32_t pass = 0, fail = 0, total = sizeof(tests) / sizeof(tests[0]);
    printf("=== modbus SIL Tests ===\n");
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
