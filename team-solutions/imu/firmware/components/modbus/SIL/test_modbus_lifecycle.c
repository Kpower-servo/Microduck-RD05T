/// @file  test_modbus_lifecycle.c
/// @brief Modbus 公共生命周期与缓冲区视图 SIL 测试。
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compat.h"
#include "modbus.h"
#include "modbus_rtu_master.h"
#include "modbus_rtu_slave.h"
#include "modbus_tcp_master.h"
#include "modbus_tcp_slave.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while (0)
#define PASS(name) printf("  PASS: %s\n", name)

typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

static uint32_t g_read_count;
static uint32_t g_write_count;
static uint32_t g_send_count;
static uint32_t g_send_length;
static uint8_t g_send_first_byte;
static uint32_t g_master_disconnect_count;
static uint32_t g_slave_disconnect_count;
static error_t g_master_disconnect_error;
static error_t g_slave_disconnect_error;
static bool g_master_stopped;
static bool g_slave_stopped;
static uint32_t g_completion_count;
static error_t g_completion_error;
static bool g_completion_had_active_request;

/// @brief 为生命周期测试提供确定性的寄存器值。
/// @param message [in,out] 接收测试值的调用期消息。
/// @return 成功返回 0，消息为 NULL 时返回 `EINVAL`。
static modbus_exception_t _on_read(struct modbus_message *message)
{
    if (message == NULL)
    {
        return EINVAL;
    }
    message->data = 0x1234U;
    g_read_count++;
    return 0;
}

/// @brief 接受生命周期测试节点发起的写操作。
/// @param message [in] 调用期写消息。
/// @return 成功返回 0，消息为 NULL 时返回 `EINVAL`。
static modbus_exception_t _on_write(const struct modbus_message *message)
{
    if (message == NULL)
    {
        return EINVAL;
    }
    g_write_count++;
    return 0;
}

/// @brief 记录一个同步的生命周期测试帧。
/// @param data [in] 调用期内的帧字节；仅当长度为 0 时才允许为 NULL。
/// @param len [in] 帧长度，单位字节。
static void _on_send(const void *data, uint32_t len)
{
    const uint8_t *bytes = (const uint8_t *)data;

    g_send_count++;
    g_send_length = len;
    g_send_first_byte = (len > 0U) ? bytes[0] : 0U;
}

/// @brief 记录一次 TCP 主站的致命停止通知。
/// @param self [in] 已置于停止状态的主站。
/// @param error [in] 致命的流错误。
static void _on_master_disconnect(modbus_tcp_master_t self, error_t error)
{
    g_master_disconnect_count++;
    g_master_disconnect_error = error;
    g_master_stopped = self->stopped;
    g_send_length = self->rx_length;
}

/// @brief 记录一次 TCP 从站的致命停止通知。
/// @param self [in] 已置于停止状态的从站。
/// @param error [in] 致命的流错误。
static void _on_slave_disconnect(modbus_tcp_slave_t self, error_t error)
{
    g_slave_disconnect_count++;
    g_slave_disconnect_error = error;
    g_slave_stopped = self->stopped;
    g_send_length = self->rx_length;
}

/// @brief 记录一次 RTU 主站的终态结果。
/// @param self [in] 其事务已完成的主站。
/// @param error [in] 终态事务结果。
static void _on_rtu_completion(modbus_rtu_master_t self, error_t error)
{
    g_completion_count++;
    g_completion_error = error;
    g_completion_had_active_request = self->has_execute;
    g_send_length = self->length;
}

/// @brief 覆盖动态根节点的创建、更新、查找与销毁。
/// @return 当所有归属与生命周期断言都通过时返回 true。
static bool test_root_dynamic_node_lifecycle(void)
{
    struct modbus_slave_root root;
    struct modbus_slave static_node;
    modbus_slave_root_t dynamic_root;
    modbus_slave_root_t null_root = NULL;
    modbus_slave_t node;
    modbus_slave_t same_node;

    ASSERT(modbus_slave_root_init(&root, _on_read, _on_write) == 0,
           "root init");
    node = modbus_slave_node_create(&root, 7U, _on_read, _on_write);
    ASSERT(node != NULL && modbus_slave_find_node(&root, 7U) == node,
           "dynamic node created and found");
    same_node = modbus_slave_node_create(&root, 7U, NULL, NULL);
    ASSERT(same_node == node && node->on_read == NULL && node->on_write == NULL,
           "duplicate create updates existing node");
    ASSERT(modbus_slave_delete_node(&root, 7U) == 0,
           "dynamic node deleted");
    ASSERT(modbus_slave_find_node(&root, 7U) == NULL,
           "deleted node no longer reachable");
    ASSERT(modbus_slave_node_create(NULL, 1U, _on_read, _on_write) == NULL,
           "NULL root create rejected");
    ASSERT(modbus_slave_delete_node(NULL, 1U) == EINVAL,
           "NULL root delete rejected");

    dynamic_root = modbus_slave_root_create(_on_read, _on_write);
    ASSERT(dynamic_root != NULL,
           "dynamic root created");
    ASSERT(modbus_slave_node_init(&static_node, 9U, _on_read, _on_write) == 0 &&
               modbus_slave_add_node(dynamic_root, &static_node) == 0,
           "static child attached to dynamic root");
    ASSERT(modbus_slave_node_create(dynamic_root, 10U, _on_read,
                                    _on_write) != NULL,
           "dynamic child attached to dynamic root");
    ASSERT(modbus_slave_root_delete(&dynamic_root) == 0 &&
               dynamic_root == NULL && static_node.owner == NULL &&
               static_node.next == NULL,
           "root deletion frees dynamic children and detaches static children");
    ASSERT(modbus_slave_root_delete(NULL) == EINVAL &&
               modbus_slave_root_delete(&null_root) == EINVAL,
           "invalid root delete rejected");

    PASS("root_dynamic_node_lifecycle");
    return true;
}

/// @brief 覆盖 RTU 主站的分配、缓冲区尾部访问、停止与销毁。
/// @return 当所有 RTU 主站生命周期断言都通过时返回 true。
static bool test_rtu_master_lifecycle_and_buffer(void)
{
    struct modbus_rtu_master invalid_master;
    struct modbus_rtu_master_config config = {
        .interval = 10U,
        .on_send = _on_send,
        .on_completion = _on_rtu_completion,
    };
    modbus_rtu_master_t master;
    modbus_rtu_master_t null_master = NULL;
    bool unchanged = true;

    (void)memset(&invalid_master, 0xA5, sizeof(invalid_master));
    config.on_send = NULL;
    ASSERT(modbus_rtu_master_init(&invalid_master, &config) == EINVAL,
           "RTU master missing send callback rejected");
    for (uint32_t i = 0U; i < sizeof(invalid_master); i++)
    {
        unchanged = unchanged &&
                    (((const uint8_t *)(const void *)&invalid_master)[i] ==
                     0xA5U);
    }
    ASSERT(unchanged,
           "RTU master invalid init preserves arbitrary object bytes");
    config.on_send = _on_send;

    master = modbus_rtu_master_create(&config);
    ASSERT(master != NULL, "RTU master create");
    ASSERT(modbus_rtu_master_buffer_size(master) == MODBUS_RTU_BUFFER_SIZE,
           "master initial buffer capacity");
    ASSERT(modbus_rtu_master_buffer_addr(master) == &master->buffer.bytes[0],
           "master initial buffer tail");
    master->length = 5U;
    ASSERT(modbus_rtu_master_buffer_size(master) == MODBUS_RTU_BUFFER_SIZE - 5U,
           "master remaining capacity");
    ASSERT(modbus_rtu_master_buffer_addr(master) == &master->buffer.bytes[5],
           "master advanced buffer tail");
    master->length = MODBUS_RTU_BUFFER_SIZE;
    ASSERT(modbus_rtu_master_buffer_size(master) == 0U &&
           modbus_rtu_master_buffer_addr(master) == NULL,
           "master full buffer sentinel");

    master->has_execute = true;
    master->timeout = 10U;
    master->interval = 5U;
    ASSERT(modbus_rtu_master_stop(master) == 0 &&
           !master->has_execute && master->length == 0U &&
           master->timeout == 0U && master->interval == 0U,
           "master stop clears runtime state");
    ASSERT(modbus_rtu_master_delete(&master) == 0 && master == NULL,
           "master delete clears owned pointer");
    ASSERT(modbus_rtu_master_create(NULL) == NULL,
           "NULL master config rejected");
    ASSERT(modbus_rtu_master_delete(NULL) == EINVAL &&
           modbus_rtu_master_delete(&null_master) == EINVAL,
           "invalid master delete rejected");
    ASSERT(modbus_rtu_master_buffer_size(NULL) == 0U &&
           modbus_rtu_master_buffer_addr(NULL) == NULL,
           "NULL master buffer query sentinel");

    PASS("rtu_master_lifecycle_and_buffer");
    return true;
}

/// @brief 覆盖 RTU 从站的分配、缓冲区尾部访问与节点归属 API。
/// @return 当所有 RTU 从站生命周期断言都通过时返回 true。
static bool test_rtu_slave_lifecycle_and_buffer(void)
{
    struct modbus_rtu_slave invalid_slave;
    struct modbus_rtu_slave_config config = {
        .interval = 10U,
        .on_send = _on_send,
        .on_read = _on_read,
        .on_write = _on_write,
    };
    modbus_rtu_slave_t slave;
    modbus_rtu_slave_t null_slave = NULL;
    modbus_slave_t removed;
    bool unchanged = true;

    (void)memset(&invalid_slave, 0x5A, sizeof(invalid_slave));
    config.on_send = NULL;
    ASSERT(modbus_rtu_slave_init(&invalid_slave, &config) == EINVAL,
           "RTU slave missing send callback rejected");
    for (uint32_t i = 0U; i < sizeof(invalid_slave); i++)
    {
        unchanged = unchanged &&
                    (((const uint8_t *)(const void *)&invalid_slave)[i] ==
                     0x5AU);
    }
    ASSERT(unchanged,
           "RTU slave invalid init preserves arbitrary object bytes");
    config.on_send = _on_send;

    slave = modbus_rtu_slave_create(&config);
    ASSERT(slave != NULL, "RTU slave create");
    ASSERT(modbus_rtu_slave_buffer_size(slave) == MODBUS_RTU_BUFFER_SIZE &&
           modbus_rtu_slave_buffer_addr(slave) == &slave->buffer.bytes[0],
           "slave initial buffer view");
    slave->length = 5U;
    ASSERT(modbus_rtu_slave_buffer_size(slave) == MODBUS_RTU_BUFFER_SIZE - 5U &&
           modbus_rtu_slave_buffer_addr(slave) == &slave->buffer.bytes[5],
           "slave advanced buffer view");
    removed = modbus_rtu_slave_create_node(slave, 7U, _on_read, _on_write);
    ASSERT(removed != NULL && modbus_slave_find_node(&slave->slave, 7U) == removed,
           "RTU wrapper creates node");
    ASSERT(modbus_rtu_slave_remove_node(slave, 7U) == 0 &&
           modbus_slave_find_node(&slave->slave, 7U) == NULL,
           "RTU wrapper removes without freeing");
    free(removed);
    ASSERT(modbus_rtu_slave_create_node(slave, 8U, _on_read, _on_write) != NULL,
           "RTU wrapper creates deletable node");
    ASSERT(modbus_rtu_slave_delete_node(slave, 8U) == 0 &&
           modbus_slave_find_node(&slave->slave, 8U) == NULL,
           "RTU wrapper deletes owned node");

    ASSERT(modbus_rtu_slave_stop(slave) == 0 &&
           slave->length == 0U && slave->interval == 0U,
           "slave stop clears runtime state");
    ASSERT(modbus_rtu_slave_delete(&slave) == 0 && slave == NULL,
           "slave delete clears owned pointer");
    ASSERT(modbus_rtu_slave_create(NULL) == NULL,
           "NULL slave config rejected");
    ASSERT(modbus_rtu_slave_delete(NULL) == EINVAL &&
           modbus_rtu_slave_delete(&null_slave) == EINVAL,
           "invalid slave delete rejected");
    ASSERT(modbus_rtu_slave_buffer_size(NULL) == 0U &&
           modbus_rtu_slave_buffer_addr(NULL) == NULL,
           "NULL slave buffer query sentinel");

    PASS("rtu_slave_lifecycle_and_buffer");
    return true;
}

/// @brief 覆盖 TCP 主站/从站的停止、缓冲区与节点生命周期 API。
/// @return 当所有静态 TCP 生命周期断言都通过时返回 true。
static bool test_tcp_lifecycle_and_buffer(void)
{
    struct modbus_tcp_master master;
    struct modbus_tcp_slave slave;
    struct modbus_slave static_node;
    struct modbus_tcp_master_config master_config = {
        .interval = 0U,
        .on_send = _on_send,
        .on_completion = NULL,
        .on_disconnect = _on_master_disconnect,
    };
    struct modbus_tcp_slave_config slave_config = {
        .on_send = _on_send,
        .on_disconnect = _on_slave_disconnect,
    };

    ASSERT(modbus_tcp_master_init(&master, &master_config) == 0,
           "TCP master init");
    ASSERT(modbus_tcp_master_buffer_size(&master) == MODBUS_TCP_BUFFER_SIZE &&
           modbus_tcp_master_buffer_addr(&master) == &master.buffer.bytes[0],
           "TCP master initial buffer view");
    master.rx_length = 5U;
    ASSERT(modbus_tcp_master_buffer_size(&master) == MODBUS_TCP_BUFFER_SIZE - 5U &&
           modbus_tcp_master_buffer_addr(&master) == &master.buffer.bytes[5],
           "TCP master advanced buffer view");
    master.has_execute = true;
    master.timeout = 10U;
    ASSERT(modbus_tcp_master_stop(&master) == 0 &&
           !master.has_execute && master.rx_length == 0U && master.timeout == 0U &&
           master.stopped,
           "TCP master stop clears transaction and enters stopped state");
    ASSERT(modbus_tcp_master_on_step(&master, 1U) == ENODEV &&
               modbus_tcp_master_buffer_size(&master) == 0U &&
               modbus_tcp_master_buffer_addr(&master) == NULL,
           "stopped TCP master rejects protocol access");
    ASSERT(modbus_tcp_master_stop(NULL) == EINVAL &&
           modbus_tcp_master_buffer_size(NULL) == 0U &&
           modbus_tcp_master_buffer_addr(NULL) == NULL,
           "TCP master NULL sentinels");

    ASSERT(modbus_tcp_slave_init(&slave, &slave_config) == 0,
           "TCP slave init");
    ASSERT(modbus_slave_node_init(&static_node, 7U, _on_read, _on_write) == 0 &&
               modbus_tcp_slave_add_node(&slave, &static_node) == 0,
           "TCP wrapper attaches static node");
    ASSERT(modbus_tcp_slave_create_node(&slave, 8U, _on_read,
                                        _on_write) != NULL,
           "TCP wrapper creates dynamic node");
    slave.rx_length = 5U;
    ASSERT(modbus_tcp_slave_stop(&slave) == 0 && slave.rx_length == 0U &&
               slave.stopped && slave.slave.slave.next == NULL &&
               static_node.owner == NULL && static_node.next == NULL,
           "TCP slave stop clears stream and releases child ownership");
    ASSERT(modbus_tcp_slave_on_recv(&slave, NULL, 0U) == ENODEV &&
               modbus_tcp_slave_add_node(&slave, &static_node) == ENODEV &&
               modbus_tcp_slave_create_node(&slave, 8U, _on_read,
                                             _on_write) == NULL,
           "stopped TCP slave rejects protocol and registry access");
    ASSERT(modbus_tcp_slave_stop(NULL) == EINVAL &&
           modbus_tcp_slave_create_node(NULL, 1U, _on_read, _on_write) == NULL &&
           modbus_tcp_slave_remove_node(NULL, 1U) == EINVAL &&
           modbus_tcp_slave_delete_node(NULL, 1U) == EINVAL,
           "TCP slave NULL arguments rejected");

    PASS("tcp_lifecycle_and_buffer");
    return true;
}

/// @brief 覆盖 TCP 主站的动态分配与销毁契约。
/// @return 当所有主站动态分配断言都通过时返回 true。
static bool test_tcp_master_dynamic_lifecycle(void)
{
    const struct modbus_tcp_master_config config = {
        .interval = 0U,
        .on_send = _on_send,
        .on_completion = NULL,
        .on_disconnect = _on_master_disconnect,
    };
    const struct modbus_tcp_master_config invalid_config = {
        .interval = 0U,
        .on_send = NULL,
        .on_completion = NULL,
        .on_disconnect = _on_master_disconnect,
    };
    modbus_tcp_master_t master;
    modbus_tcp_master_t null_master = NULL;

    master = modbus_tcp_master_create(&config);
    ASSERT(master != NULL && !master->stopped &&
               master->next_transaction_id == 1U,
           "TCP master create uses the primary init path");
    ASSERT(modbus_tcp_master_delete(&master) == 0 && master == NULL,
           "TCP master delete clears the owned handle");
    ASSERT(modbus_tcp_master_create(NULL) == NULL &&
               modbus_tcp_master_create(&invalid_config) == NULL,
           "TCP master create rejects invalid configuration");
    ASSERT(modbus_tcp_master_delete(NULL) == EINVAL &&
               modbus_tcp_master_delete(&null_master) == EINVAL,
           "TCP master delete rejects NULL arguments");

    PASS("tcp_master_dynamic_lifecycle");
    return true;
}

/// @brief 覆盖 TCP 从站的动态分配、销毁与子节点清理。
/// @return 当所有从站动态分配断言都通过时返回 true。
static bool test_tcp_slave_dynamic_lifecycle(void)
{
    const struct modbus_tcp_slave_config config = {
        .on_send = _on_send,
        .on_disconnect = _on_slave_disconnect,
    };
    struct modbus_slave static_node;
    modbus_tcp_slave_t slave;
    modbus_tcp_slave_t null_slave = NULL;

    slave = modbus_tcp_slave_create(&config);
    ASSERT(slave != NULL && !slave->stopped,
           "TCP slave create uses the primary init path");
    ASSERT(modbus_slave_node_init(&static_node, 7U, _on_read, _on_write) == 0 &&
               modbus_tcp_slave_add_node(slave, &static_node) == 0 &&
               modbus_tcp_slave_create_node(slave, 8U, _on_read,
                                             _on_write) != NULL,
           "dynamic TCP slave owns static and dynamic child links");
    ASSERT(modbus_tcp_slave_delete(&slave) == 0 && slave == NULL &&
               static_node.owner == NULL && static_node.next == NULL,
           "TCP slave delete frees dynamic children and detaches static children");
    ASSERT(modbus_tcp_slave_create(NULL) == NULL,
           "TCP slave create rejects NULL configuration");
    ASSERT(modbus_tcp_slave_delete(NULL) == EINVAL &&
               modbus_tcp_slave_delete(&null_slave) == EINVAL,
           "TCP slave delete rejects NULL arguments");

    PASS("tcp_slave_dynamic_lifecycle");
    return true;
}

static const test_t tests[] = {
    {"root_dynamic_node_lifecycle", test_root_dynamic_node_lifecycle},
    {"rtu_master_lifecycle_and_buffer", test_rtu_master_lifecycle_and_buffer},
    {"rtu_slave_lifecycle_and_buffer", test_rtu_slave_lifecycle_and_buffer},
    {"tcp_lifecycle_and_buffer", test_tcp_lifecycle_and_buffer},
    {"tcp_master_dynamic_lifecycle", test_tcp_master_dynamic_lifecycle},
    {"tcp_slave_dynamic_lifecycle", test_tcp_slave_dynamic_lifecycle},
};

/// @brief 运行 Modbus 生命周期 SIL 测试表。
/// @return 全部测试通过时返回 0，否则返回 1。
int main(void)
{
    uint32_t pass = 0U;
    uint32_t fail = 0U;
    uint32_t total = (uint32_t)(sizeof(tests) / sizeof(tests[0]));

    printf("=== modbus lifecycle SIL Tests ===\n");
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
    printf("\n=== %lu/%lu passed", (unsigned long)pass, (unsigned long)total);
    if (fail > 0U)
    {
        printf(", %lu FAILED", (unsigned long)fail);
    }
    printf(" ===\n");
    return (fail > 0U) ? 1 : 0;
}
