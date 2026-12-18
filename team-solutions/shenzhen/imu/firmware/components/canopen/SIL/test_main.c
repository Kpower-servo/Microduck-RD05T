/// @file  test_main.c
/// @brief CANopen CiA-301 组件的软件在环（SIL）测试。
#include "../canopen.h"
#include "../../base/base.h"

#include <stdio.h>
#include <string.h>

#if CANOPEN_ENABLE_401
#include "../canopen_slave_401.h"
#endif
#if CANOPEN_ENABLE_406
#include "../canopen_slave_406.h"
#endif
#if CANOPEN_ENABLE_402
#include "../canopen_slave_402.h"
#endif
#if CANOPEN_ENABLE_302
#include "../canopen_slave_302.h"
#endif
#if CANOPEN_ENABLE_304
#include "../canopen_slave_304.h"
#endif

/// @brief 检查 SYNC 窗口与全宽时序增量。
/// @return 时序回归项通过时返回 true。
bool test_sync_timing(void);
#if CANOPEN_ENABLE_304 || CANOPEN_ENABLE_305
/// @brief 通过完整的从站检查剖面派发与总线静默。
/// @return 已启用的剖面集成回归项通过时返回 true。
bool test_profile_integration(void);
#endif
#if CANOPEN_ENABLE_304
/// @brief 检查安全帧对配与独立的接收定时器。
/// @return 时序回归项通过时返回 true。
bool test_safety_timing(void);
#endif
#if CANOPEN_ENABLE_305
/// @brief 检查 LSS 激活时序与物理驱动回调。
/// @return 时序回归项通过时返回 true。
bool test_lss_timing(void);
#endif

#define TEST_ASSERT(condition)                                                \
    do                                                                        \
    {                                                                         \
        if (!(condition))                                                     \
        {                                                                     \
            (void)printf("FAIL %s:%d: %s\n", __FILE__, __LINE__,            \
                         #condition);                                         \
            return false;                                                     \
        }                                                                     \
    } while (0)

static struct canopen_slave g_slave;
static struct canopen_master g_master;
static bool g_route_master_to_slave;
static bool g_route_slave_to_master;
static uint32_t g_scalar;
static bool g_boolean;
static uint8_t g_domain[4096];
static uint32_t g_domain_length;
static uint8_t g_upload_source[4096];
static uint32_t g_upload_source_length;
static uint32_t g_od_abort_count;
static uint32_t g_slave_send_count;
static struct canopen_frame g_last_slave_frame;
static uint32_t g_master_send_count;
static uint32_t g_nmt_count;
static canopen_nmt_state_t g_last_nmt_state;
static uint32_t g_reset_count;
static bool g_last_reset_communication_only;
static uint32_t g_slave_pdo_count;
static uint32_t g_master_pdo_count;
static uint32_t g_master_pdo_value;
static uint32_t g_master_rpdo_value;
static uint32_t g_sdo_complete_count;
static struct canopen_sdo_result g_sdo_result;
static uint32_t g_emcy_count;
static struct canopen_emcy g_last_emcy;
static uint8_t g_last_emcy_node;
static uint32_t g_node_state_count;
static struct canopen_remote_node_state g_last_node_state;
static uint32_t g_sync_count;
static uint8_t g_last_sync_counter;
static uint32_t g_time_count;
static uint64_t g_last_time;
static uint32_t g_store_count;
static uint32_t g_restore_count;
static bool g_start_during_bootup;
static bool g_stop_during_sync;
static uint8_t g_drop_download_sequence;
static uint8_t g_drop_upload_sequence;

/// @brief 重置所有应用可观测的 SIL 状态。
static void _test_state_reset(void)
{
    g_route_master_to_slave = true;
    g_route_slave_to_master = true;
    g_scalar = 0U;
    g_boolean = false;
    g_domain_length = 0U;
    g_upload_source_length = 0U;
    g_od_abort_count = 0U;
    g_slave_send_count = 0U;
    (void)memset(&g_last_slave_frame, 0, sizeof(g_last_slave_frame));
    g_master_send_count = 0U;
    g_nmt_count = 0U;
    g_last_nmt_state = CANOPEN_NMT_STATE_INITIALIZING;
    g_reset_count = 0U;
    g_last_reset_communication_only = false;
    g_slave_pdo_count = 0U;
    g_master_pdo_count = 0U;
    g_master_pdo_value = 0U;
    g_master_rpdo_value = 0U;
    g_sdo_complete_count = 0U;
    (void)memset(&g_sdo_result, 0, sizeof(g_sdo_result));
    g_emcy_count = 0U;
    (void)memset(&g_last_emcy, 0, sizeof(g_last_emcy));
    g_last_emcy_node = 0U;
    g_node_state_count = 0U;
    (void)memset(&g_last_node_state, 0, sizeof(g_last_node_state));
    g_sync_count = 0U;
    g_last_sync_counter = 0U;
    g_time_count = 0U;
    g_last_time = 0U;
    g_store_count = 0U;
    g_restore_count = 0U;
    g_start_during_bootup = false;
    g_stop_during_sync = false;
    g_drop_download_sequence = 0U;
    g_drop_upload_sequence = 0U;
    (void)memset(g_domain, 0, sizeof(g_domain));
    (void)memset(g_upload_source, 0, sizeof(g_upload_source));
}

/// @brief 将一次从站发送路由到管理器。
static void _test_slave_send(canopen_slave_t self,
                             const struct canopen_frame *frame)
{
    (void)self;
    g_slave_send_count++;
    g_last_slave_frame = *frame;
    if (g_drop_upload_sequence != 0U &&
        g_slave.sdo_servers[0].active &&
        g_slave.sdo_servers[0].mode == CANOPEN_SDO_MODE_BLOCK &&
        g_slave.sdo_servers[0].direction == CANOPEN_SDO_UPLOAD &&
        U8_GET_FIELD(frame->payload.bytes[0], 1U, 7U) ==
            g_drop_upload_sequence)
    {
        g_drop_upload_sequence = 0U;
        return;
    }
    if (g_start_during_bootup &&
        frame->id == CANOPEN_COB_ID_HEARTBEAT_BASE + 1U &&
        frame->dlc == 1U && frame->payload.heartbeat.state == 0U)
    {
        g_start_during_bootup = false;
        (void)canopen_master_nmt_send(&g_master, 1U,
                                      CANOPEN_NMT_CMD_START);
    }
    if (g_route_slave_to_master)
    {
        (void)canopen_master_recv(&g_master, frame);
    }
}

/// @brief 将一次管理器发送路由到从站。
static void _test_master_send(canopen_master_t self,
                              const struct canopen_frame *frame)
{
    (void)self;
    g_master_send_count++;
    if (g_drop_download_sequence != 0U &&
        g_master.sdo_clients[0].active &&
        g_master.sdo_clients[0].mode == CANOPEN_SDO_MODE_BLOCK &&
        g_master.sdo_clients[0].direction == CANOPEN_SDO_DOWNLOAD &&
        (g_master.sdo_clients[0].state == CANOPEN_SDO_STATE_DOWNLOAD_BLOCK ||
         g_master.sdo_clients[0].state ==
             CANOPEN_SDO_STATE_DOWNLOAD_BLOCK_END) &&
        U8_GET_FIELD(frame->payload.bytes[0], 1U, 7U) ==
            g_drop_download_sequence)
    {
        g_drop_download_sequence = 0U;
        return;
    }
    if (g_route_master_to_slave)
    {
        (void)canopen_slave_recv(&g_slave, frame);
    }
}

/// @brief 为 SDO 与 PDO 测试提供应用层对象字典对象。
static canopen_abort_code_t _test_od(canopen_slave_t self,
                                     struct canopen_od_request *request)
{
    (void)self;
    if (request->operation == CANOPEN_OD_ABORT)
    {
        g_od_abort_count++;
        return CANOPEN_ABORT_NONE;
    }
    if ((request->index == CANOPEN_OD_INDEX_STORE_PARAMETERS ||
         request->index == CANOPEN_OD_INDEX_RESTORE_DEFAULTS) &&
        request->subindex <= 3U)
    {
        if (request->operation == CANOPEN_OD_QUERY)
        {
            request->query.info = (struct canopen_od_info){
                .object_code = request->subindex == 0U
                                   ? CANOPEN_OBJECT_ARRAY
                                   : CANOPEN_OBJECT_VAR,
                .data_type = request->subindex == 0U
                                 ? CANOPEN_DATA_UNSIGNED8
                                 : CANOPEN_DATA_UNSIGNED32,
                .access = request->subindex == 0U ? CANOPEN_OD_ACCESS_RO
                                                  : CANOPEN_OD_ACCESS_RW,
                .size = request->subindex == 0U ? 1U : 4U,
                .pdo_mappable = false};
            return CANOPEN_ABORT_NONE;
        }
        if (request->operation == CANOPEN_OD_READ)
        {
            uint32_t value = request->subindex == 0U
                                 ? 3U
                                 : (request->index ==
                                            CANOPEN_OD_INDEX_STORE_PARAMETERS
                                        ? 2U
                                        : 1U);
            uint32_t value_le = CPU_TO_LE32(value);
            uint8_t size = request->subindex == 0U ? 1U : 4U;

            if (request->offset != 0U || request->read.capacity < size)
            {
                return CANOPEN_ABORT_LENGTH_LOW;
            }
            (void)memcpy(request->read.data, &value_le, size);
            request->read.length = size;
            request->read.first = true;
            request->read.last = true;
            return CANOPEN_ABORT_NONE;
        }
        if (request->operation == CANOPEN_OD_WRITE)
        {
            uint32_t value_le;
            uint32_t value;
            uint32_t signature =
                request->index == CANOPEN_OD_INDEX_STORE_PARAMETERS
                    ? CANOPEN_STORE_SIGNATURE
                    : CANOPEN_RESTORE_SIGNATURE;

            if (request->subindex == 0U || request->offset != 0U ||
                request->write.length != sizeof(value_le) ||
                !request->write.first || !request->write.last)
            {
                return CANOPEN_ABORT_LENGTH;
            }
            (void)memcpy(&value_le, request->write.data, sizeof(value_le));
            value = LE32_TO_CPU(value_le);
            if (value != signature)
            {
                return CANOPEN_ABORT_DATA_STORE;
            }
            if (request->index == CANOPEN_OD_INDEX_STORE_PARAMETERS)
            {
                g_store_count++;
            }
            else
            {
                g_restore_count++;
            }
            return CANOPEN_ABORT_NONE;
        }
    }
    if (request->index == 0x2000U && request->subindex == 0U)
    {
        if (request->operation == CANOPEN_OD_QUERY)
        {
            request->query.info = (struct canopen_od_info){
                .object_code = CANOPEN_OBJECT_VAR,
                .data_type = CANOPEN_DATA_UNSIGNED32,
                .access = CANOPEN_OD_ACCESS_RW,
                .size = 4U,
                .pdo_mappable = true};
            return CANOPEN_ABORT_NONE;
        }
        if (request->operation == CANOPEN_OD_READ)
        {
            uint32_t value_le = CPU_TO_LE32(g_scalar);
            uint8_t bytes[4];
            uint32_t remaining;
            uint32_t length;
            (void)memcpy(bytes, &value_le, sizeof(bytes));
            if (request->offset > sizeof(bytes))
            {
                return CANOPEN_ABORT_LENGTH_HIGH;
            }
            remaining = sizeof(bytes) - request->offset;
            length = remaining < request->read.capacity
                         ? remaining
                         : request->read.capacity;
            (void)memcpy(request->read.data, &bytes[request->offset], length);
            request->read.length = length;
            request->read.first = request->offset == 0U;
            request->read.last = length == remaining;
            return CANOPEN_ABORT_NONE;
        }
        if (request->operation == CANOPEN_OD_WRITE)
        {
            uint32_t value_le;
            if (request->offset != 0U || request->write.length != 4U ||
                !request->write.first || !request->write.last)
            {
                return CANOPEN_ABORT_LENGTH;
            }
            (void)memcpy(&value_le, request->write.data, sizeof(value_le));
            g_scalar = LE32_TO_CPU(value_le);
            return CANOPEN_ABORT_NONE;
        }
    }
    if (request->index == 0x2001U && request->subindex == 0U)
    {
        if (request->operation == CANOPEN_OD_QUERY)
        {
            request->query.info = (struct canopen_od_info){
                .object_code = CANOPEN_OBJECT_DOMAIN,
                .data_type = CANOPEN_DATA_DOMAIN,
                .access = CANOPEN_OD_ACCESS_RW,
                .size = g_upload_source_length,
                .pdo_mappable = false};
            return CANOPEN_ABORT_NONE;
        }
        if (request->operation == CANOPEN_OD_READ)
        {
            uint32_t remaining;
            uint32_t length;
            if (request->offset > g_upload_source_length)
            {
                return CANOPEN_ABORT_LENGTH_HIGH;
            }
            remaining = g_upload_source_length - request->offset;
            length = remaining < request->read.capacity
                         ? remaining
                         : request->read.capacity;
            if (length > 0U)
            {
                (void)memcpy(request->read.data,
                             &g_upload_source[request->offset], length);
            }
            request->read.length = length;
            request->read.first = request->offset == 0U;
            request->read.last = length == remaining;
            return CANOPEN_ABORT_NONE;
        }
        if (request->operation == CANOPEN_OD_WRITE)
        {
            if (request->write.first)
            {
                g_domain_length = 0U;
            }
            if (request->offset != g_domain_length ||
                request->write.length > sizeof(g_domain) - g_domain_length)
            {
                return CANOPEN_ABORT_LENGTH;
            }
            if (request->write.length > 0U)
            {
                (void)memcpy(&g_domain[g_domain_length], request->write.data,
                             request->write.length);
            }
            g_domain_length += request->write.length;
            return CANOPEN_ABORT_NONE;
        }
    }
    if (request->index == 0x2002U && request->subindex == 0U)
    {
        if (request->operation == CANOPEN_OD_QUERY)
        {
            request->query.info = (struct canopen_od_info){
                .object_code = CANOPEN_OBJECT_VAR,
                .data_type = CANOPEN_DATA_BOOLEAN,
                .access = CANOPEN_OD_ACCESS_RW,
                .size = 1U,
                .pdo_mappable = true};
            return CANOPEN_ABORT_NONE;
        }
        if (request->operation == CANOPEN_OD_READ)
        {
            if (request->offset != 0U || request->read.capacity == 0U)
            {
                return CANOPEN_ABORT_LENGTH_LOW;
            }
            *(uint8_t *)request->read.data = g_boolean ? 1U : 0U;
            request->read.length = 1U;
            request->read.first = true;
            request->read.last = true;
            return CANOPEN_ABORT_NONE;
        }
        if (request->operation == CANOPEN_OD_WRITE)
        {
            if (request->offset != 0U || request->write.length != 1U ||
                !request->write.first || !request->write.last)
            {
                return CANOPEN_ABORT_LENGTH;
            }
            g_boolean = (*(const uint8_t *)request->write.data & 1U) != 0U;
            return CANOPEN_ABORT_NONE;
        }
    }
    return CANOPEN_ABORT_NOT_EXIST;
}

/// @brief 观测从站的 PDO 活动。
static error_t _test_slave_pdo(canopen_slave_t self,
                               struct canopen_pdo_message *message)
{
    (void)self;
    (void)message;
    g_slave_pdo_count++;
    return 0;
}

/// @brief 提供管理器 RPDO 数据并观测 TPDO 数据。
static error_t _test_master_pdo(canopen_master_t self,
                                struct canopen_pdo_message *message)
{
    (void)self;
    g_master_pdo_count++;
    if (message->direction == CANOPEN_PDO_PRODUCE)
    {
        uint32_t value_le = CPU_TO_LE32(g_master_rpdo_value);
        if (message->produce.capacity < sizeof(value_le))
        {
            return ENOBUFS;
        }
        (void)memcpy(message->produce.data, &value_le, sizeof(value_le));
        message->produce.length = sizeof(value_le);
        return 0;
    }
    if (message->consume.length == 4U)
    {
        uint32_t value_le;
        (void)memcpy(&value_le, message->consume.data, sizeof(value_le));
        g_master_pdo_value = LE32_TO_CPU(value_le);
    }
    return 0;
}

/// @brief 观测受控设备的 NMT 变化。
static void _test_nmt(canopen_slave_t self, canopen_nmt_state_t state)
{
    (void)self;
    g_nmt_count++;
    g_last_nmt_state = state;
}

/// @brief 丢弃一次从站发送，用于实例隔离测试。
static void _test_noop_slave_send(canopen_slave_t self,
                                  const struct canopen_frame *frame)
{
    (void)self;
    (void)frame;
}

/// @brief 观测受控设备的复位请求。
static void _test_reset(canopen_slave_t self, bool communication_only)
{
    (void)self;
    g_reset_count++;
    g_last_reset_communication_only = communication_only;
}

/// @brief 观测已完成的管理器 SDO 事务。
static void _test_sdo_complete(canopen_master_t self,
                               const struct canopen_sdo_result *result)
{
    (void)self;
    g_sdo_complete_count++;
    g_sdo_result = *result;
}

/// @brief 观测管理器的 EMCY 消费。
static void _test_master_emcy(canopen_master_t self, uint8_t node_id,
                              const struct canopen_emcy *emcy)
{
    (void)self;
    g_emcy_count++;
    g_last_emcy_node = node_id;
    g_last_emcy = *emcy;
}

/// @brief 观测管理器的远端节点变化。
static void _test_master_node(canopen_master_t self,
                              const struct canopen_remote_node_state *state)
{
    (void)self;
    g_node_state_count++;
    g_last_node_state = *state;
}

/// @brief 观测管理器的 SYNC 消费。
static void _test_master_sync(canopen_master_t self, uint8_t counter)
{
    g_sync_count++;
    g_last_sync_counter = counter;
    if (g_stop_during_sync)
    {
        g_stop_during_sync = false;
        (void)canopen_master_nmt_send(self, 1U, CANOPEN_NMT_CMD_STOP);
    }
}

/// @brief 观测管理器的 TIME 消费。
static void _test_master_time(canopen_master_t self, uint64_t timestamp_ms)
{
    (void)self;
    g_time_count++;
    g_last_time = timestamp_ms;
}

/// @brief 初始化一对互连的管理器与受控设备。
static bool _test_pair_init(void)
{
    static const struct canopen_sdo_server_config server_channels[] = {
        {.request_cob_id = 0x601U,
         .response_cob_id = 0x581U,
         .client_node_id = 0U}};
    static const struct canopen_sdo_client_config client_channels[] = {
        {.request_cob_id = 0x601U,
         .response_cob_id = 0x581U,
         .server_node_id = 1U}};
    static const struct canopen_pdo_config slave_tpdos[] = {
        {.cob_id = 0x181U,
         .transmission_type = 255U,
         .mapping = {{.index = 0x2000U,
                      .subindex = 0U,
                      .bit_length = 32U}},
         .mapping_count = 1U},
        {.cob_id = 0x281U,
         .transmission_type = 1U,
         .mapping = {{.index = 0x2000U,
                      .subindex = 0U,
                      .bit_length = 32U}},
         .mapping_count = 1U}};
    static const struct canopen_pdo_config slave_rpdos[] = {
        {.cob_id = 0x201U,
         .transmission_type = 255U,
         .mapping = {{.index = 0x2000U,
                      .subindex = 0U,
                      .bit_length = 32U}},
         .mapping_count = 1U}};
    static const struct canopen_pdo_config master_rpdos[] = {
        {.cob_id = 0x201U, .transmission_type = 255U}};
    static const struct canopen_pdo_config master_tpdos[] = {
        {.cob_id = 0x181U, .transmission_type = 255U},
        {.cob_id = 0x281U, .transmission_type = 1U}};
    static const struct canopen_heartbeat_consumer_config consumers[] = {
        {.node_id = 1U, .timeout_ms = 5U}};
    static const struct canopen_heartbeat_consumer_config slave_consumers[] = {
        {.node_id = 2U, .timeout_ms = 7U}};
    static const struct canopen_emcy_consumer_config slave_emcy_consumers[] = {
        {.node_id = 2U, .cob_id = 0x82U}};
    static const struct canopen_emcy_consumer_config master_emcy_consumers[] = {
        {.node_id = 1U, .cob_id = 0x81U},
        {.node_id = 2U,
         .cob_id = CANOPEN_COB_FLAG_EXTENDED | 0x12345U}};
    struct canopen_slave_config slave_config = {
        .node_id = 1U,
        .device_type = 0x00000001UL,
        .identity = {.highest_subindex = 4U,
                     .vendor_id = 1U,
                     .product_code = 2U,
                     .revision_number = 3U,
                     .serial_number = 4U},
        .device_name = "SIL device",
        .hardware_version = "1.0",
        .software_version = "1.0",
        .sync_cob_id = CANOPEN_SYNC_FLAG_PRODUCER | 0x80U,
        .sync_cycle_us = 1500U,
        .sync_window_us = 500U,
        .sync_overflow = 4U,
        .time_cob_id = CANOPEN_TIME_FLAG_PRODUCER |
                       CANOPEN_TIME_FLAG_CONSUMER | 0x100U,
        .emcy_cob_id = 0x81U,
        .heartbeat_producer_ms = 2U,
        .sdo_servers = server_channels,
        .sdo_server_count = 1U,
        .tpdos = slave_tpdos,
        .tpdo_count = 2U,
        .rpdos = slave_rpdos,
        .rpdo_count = 1U,
        .heartbeat_consumers = slave_consumers,
        .heartbeat_consumer_count = 1U,
        .emcy_consumers = slave_emcy_consumers,
        .emcy_consumer_count = 1U,
        .on_send = _test_slave_send,
        .on_od = _test_od,
        .on_pdo = _test_slave_pdo,
        .on_nmt = _test_nmt,
        .on_reset = _test_reset};
    struct canopen_master_config master_config = {
        .sync_cob_id = 0x80U,
        .sync_window_us = 500U,
        .sync_overflow = 4U,
        .time_cob_id = CANOPEN_TIME_FLAG_CONSUMER | 0x100U,
        .sdo_clients = client_channels,
        .sdo_client_count = 1U,
        .rpdos = master_rpdos,
        .rpdo_count = 1U,
        .tpdos = master_tpdos,
        .tpdo_count = 2U,
        .heartbeat_consumers = consumers,
        .heartbeat_consumer_count = 1U,
        .emcy_consumers = master_emcy_consumers,
        .emcy_consumer_count = 2U,
        .on_send = _test_master_send,
        .on_pdo = _test_master_pdo,
        .on_sdo_complete = _test_sdo_complete,
        .on_emcy = _test_master_emcy,
        .on_node_state = _test_master_node,
        .on_sync = _test_master_sync,
        .on_time = _test_master_time};

    (void)memset(&g_slave, 0xA5, sizeof(g_slave));
    (void)memset(&g_master, 0x5A, sizeof(g_master));
    TEST_ASSERT(canopen_master_init(&g_master, &master_config) == 0);
    TEST_ASSERT(canopen_slave_init(&g_slave, &slave_config) == 0);
    return true;
}

/// @brief 验证生命周期、启动报文、NMT 与复位行为。
static bool test_lifecycle_nmt(void)
{
    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_INITIALIZING);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_PRE_OP);
    TEST_ASSERT(g_last_node_state.node_id == 1U);
    TEST_ASSERT(g_last_node_state.booted);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_OPERATIONAL);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_STOP) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_STOPPED);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_RESET_COMM) == 0);
    TEST_ASSERT(g_reset_count == 1U);
    TEST_ASSERT(g_last_reset_communication_only);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_INITIALIZING);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_PRE_OP);
    return true;
}

/// @brief 验证启动报文的发送重入不会覆盖更新的 NMT 状态。
static bool test_bootup_nmt_reentry(void)
{
    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    g_start_during_bootup = true;
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_OPERATIONAL);
    TEST_ASSERT(g_nmt_count == 1U);
    TEST_ASSERT(g_last_nmt_state == CANOPEN_NMT_STATE_OPERATIONAL);
    return true;
}

/// @brief 验证同步的 NMT stop 会终止原有的 SYNC 生产者路径。
static bool test_sync_nmt_reentry(void)
{
    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    g_stop_during_sync = true;
    TEST_ASSERT(canopen_slave_sync_send(&g_slave) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_STOPPED);
    TEST_ASSERT(g_master_pdo_count == 0U);
    TEST_ASSERT(!g_slave.sync_window_open);
    return true;
}

/// @brief 验证 Pre-operational 允许 SYNC 与 TIME，但不允许 PDO。
static bool test_preop_service_gating(void)
{
    struct canopen_frame sync = {
        .id = CANOPEN_COB_ID_SYNC_DEFAULT,
        .dlc = 1U,
        .payload.sync = {.counter = 2U}};

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_PRE_OP);
    TEST_ASSERT(canopen_slave_sync_send(&g_slave) == 0);
    TEST_ASSERT(g_sync_count == 1U);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &sync) == 0);
    TEST_ASSERT(g_slave.sync_counter == 2U);
    TEST_ASSERT(g_slave_pdo_count == 0U);
    TEST_ASSERT(canopen_slave_time_send(&g_slave, 1234U) == 0);
    TEST_ASSERT(g_time_count == 1U && g_last_time == 1234U);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_STOP) == 0);
    TEST_ASSERT(canopen_slave_sync_send(&g_slave) == EPERM);
    TEST_ASSERT(canopen_slave_time_send(&g_slave, 1234U) == EPERM);
    return true;
}

/// @brief 验证核心与应用层对象字典的访问。
static bool test_object_dictionary(void)
{
    uint32_t value;
    uint32_t length;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_DEVICE_TYPE, 0U, &value,
                    &length) == 0);
    TEST_ASSERT(length == 4U);
    TEST_ASSERT(LE32_TO_CPU(value) == 1U);
    value = CPU_TO_LE32(0x12345678UL);
    TEST_ASSERT(canopen_slave_od_write(&g_slave, 0x2000U, 0U, &value,
                                       sizeof(value)) == 0);
    TEST_ASSERT(g_scalar == 0x12345678UL);
    length = sizeof(value);
    value = 0U;
    TEST_ASSERT(canopen_slave_od_read(&g_slave, 0x2000U, 0U, &value,
                                      &length) == 0);
    TEST_ASSERT(LE32_TO_CPU(value) == 0x12345678UL);
    return true;
}

/// @brief 验证可选的存储与恢复对象使用统一的对象字典钩子。
static bool test_storage_objects(void)
{
    uint32_t value;
    uint32_t length;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    value = 0U;
    length = 1U;
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_STORE_PARAMETERS, 0U, &value,
                    &length) == 0);
    TEST_ASSERT(length == 1U && (uint8_t)value == 3U);
    value = 0U;
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_STORE_PARAMETERS, 2U, &value,
                    &length) == 0);
    TEST_ASSERT(LE32_TO_CPU(value) == 2U);
    value = CPU_TO_LE32(0U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_STORE_PARAMETERS, 2U, &value,
                    sizeof(value)) == EINVAL);
    value = CPU_TO_LE32(CANOPEN_STORE_SIGNATURE);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_STORE_PARAMETERS, 2U, &value,
                    sizeof(value)) == 0);
    TEST_ASSERT(g_store_count == 1U);
    value = 0U;
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_RESTORE_DEFAULTS, 3U, &value,
                    &length) == 0);
    TEST_ASSERT(LE32_TO_CPU(value) == 1U);
    value = CPU_TO_LE32(CANOPEN_RESTORE_SIGNATURE);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_RESTORE_DEFAULTS, 3U, &value,
                    sizeof(value)) == 0);
    TEST_ASSERT(g_restore_count == 1U);
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_STORE_PARAMETERS, 4U, &value,
                    &length) == ENOENT);
    return true;
}

/// @brief 验证核心对象字典记录的 CiA-301 精确宽度与字节布局。
static bool test_core_od_layout(void)
{
    uint8_t value[4] = {0};
    uint32_t length = sizeof(value);
    uint32_t cob_id;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_HEARTBEAT_CONSUMER, 1U,
                    value, &length) == 0);
    TEST_ASSERT(length == 4U);
    TEST_ASSERT(value[0] == 7U && value[1] == 0U && value[2] == 0U &&
                value[3] == 2U);
    value[0] = 9U;
    value[1] = 0U;
    value[2] = 0U;
    value[3] = 3U;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_HEARTBEAT_CONSUMER, 1U,
                    value, sizeof(value)) == 0);
    (void)memset(value, 0, sizeof(value));
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_HEARTBEAT_CONSUMER, 1U,
                    value, &length) == 0);
    TEST_ASSERT(value[0] == 9U && value[1] == 0U && value[2] == 0U &&
                value[3] == 3U);
    value[2] = 1U;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_HEARTBEAT_CONSUMER, 1U,
                    value, sizeof(value)) == EINVAL);
    (void)memset(value, 0, sizeof(value));
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_HEARTBEAT_CONSUMER, 1U,
                    value, sizeof(value)) == 0);
    {
        struct canopen_remote_node_state state;
        TEST_ASSERT(!canopen_slave_node_state_get(&g_slave, 3U, &state));
    }
    length = 1U;
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE, 0U, value,
                    &length) == 0);
    TEST_ASSERT(length == 1U && value[0] == 2U);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE, 3U, value,
                    &length) == ENOENT);
    cob_id = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x601U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE, 1U, &cob_id,
                    sizeof(cob_id)) == EPERM);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE, 2U, &cob_id,
                    sizeof(cob_id)) == EPERM);
    value[0] = 0xA5U;
    length = 1U;
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 4U, value,
                    &length) == ENOENT);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 4U, value,
                    1U) == ENOENT);
    return true;
}

/// @brief 验证 EMCY 消费者、错误行为与通信复位。
static bool test_communication_profile_runtime(void)
{
    struct canopen_frame emcy_frame = {
        .id = 0x82U,
        .dlc = 8U,
        .payload.emcy = {.error_code_le = 0x3412U,
                         .error_register = 0x10U}};
    struct canopen_frame heartbeat = {
        .id = CANOPEN_COB_ID_HEARTBEAT_BASE + 2U,
        .dlc = 1U,
        .payload.heartbeat = {.state = CANOPEN_NMT_STATE_OPERATIONAL}};
    uint32_t value32;
    uint32_t length;
    uint16_t value16;
    uint8_t value8;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());

    length = sizeof(value8);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_CONSUMER, 0U, &value8,
                    &length) == 0);
    TEST_ASSERT(length == 1U && value8 == 1U);
    length = sizeof(value32);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_CONSUMER, 1U, &value32,
                    &length) == 0);
    TEST_ASSERT(LE32_TO_CPU(value32) == 0x82U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_CONSUMER, 0U, &value8,
                    sizeof(value8)) == EPERM);

    TEST_ASSERT(canopen_master_recv(&g_master, &emcy_frame) == 0);
    TEST_ASSERT(g_emcy_count == 0U);
    emcy_frame.id = 0x81U;
    TEST_ASSERT(canopen_master_recv(&g_master, &emcy_frame) == 0);
    TEST_ASSERT(g_emcy_count == 1U && g_last_emcy_node == 1U);
    emcy_frame.id = 0x12345U;
    emcy_frame.ide = 1U;
    TEST_ASSERT(canopen_master_recv(&g_master, &emcy_frame) == 0);
    TEST_ASSERT(g_emcy_count == 2U && g_last_emcy_node == 2U);

    value32 = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x83U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_CONSUMER, 1U, &value32,
                    sizeof(value32)) == EINVAL);
    value32 = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x82U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_CONSUMER, 1U, &value32,
                    sizeof(value32)) == 0);
    value32 = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x83U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_CONSUMER, 1U, &value32,
                    sizeof(value32)) == 0);
    value32 = CPU_TO_LE32(0x83U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_CONSUMER, 1U, &value32,
                    sizeof(value32)) == 0);

    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(canopen_slave_on_busoff(&g_slave) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_PRE_OP);
    length = sizeof(value8);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_REGISTER, 0U, &value8,
                    &length) == 0);
    TEST_ASSERT(value8 == 0x11U);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &heartbeat) == 0);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 7000U) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_PRE_OP);
    TEST_ASSERT(g_last_emcy.error_code == 0x8130U);

    value8 = CANOPEN_ERROR_BEHAVIOR_NO_CHANGE;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_BEHAVIOR, 1U, &value8,
                    sizeof(value8)) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &heartbeat) == 0);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 7000U) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_OPERATIONAL);

    value8 = CANOPEN_ERROR_BEHAVIOR_STOPPED;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_BEHAVIOR, 1U, &value8,
                    sizeof(value8)) == 0);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &heartbeat) == 0);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 7000U) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_STOPPED);

    value16 = CPU_TO_LE16(9U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_HEARTBEAT_PRODUCER, 0U,
                    &value16, sizeof(value16)) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_RESET_COMM) == 0);
    length = sizeof(value16);
    value16 = 0U;
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_HEARTBEAT_PRODUCER, 0U,
                    &value16, &length) == 0);
    TEST_ASSERT(LE16_TO_CPU(value16) == 2U);
    length = sizeof(value8);
    value8 = 0xFFU;
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_BEHAVIOR, 1U, &value8,
                    &length) == 0);
    TEST_ASSERT(value8 == CANOPEN_ERROR_BEHAVIOR_PRE_OP);
    length = sizeof(value32);
    value32 = 0U;
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_CONSUMER, 1U, &value32,
                    &length) == 0);
    TEST_ASSERT(LE32_TO_CPU(value32) == 0x82U);
    value8 = 0U;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_REGISTER, 0U, &value8,
                    sizeof(value8)) == EPERM);
    return true;
}

/// @brief 验证两个标准的 0x1029 错误行为表项。
static bool test_error_behavior_object(void)
{
    struct canopen_emcy emcy = {
        .error_code = 0x5000U, .error_register = 0x21U};
    uint32_t length;
    uint8_t value;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);

    length = sizeof(value);
    value = 0U;
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_BEHAVIOR, 0U, &value,
                    &length) == 0);
    TEST_ASSERT(value == 2U);
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_BEHAVIOR, 2U, &value,
                    &length) == 0);
    TEST_ASSERT(value == CANOPEN_ERROR_BEHAVIOR_PRE_OP);

    value = CANOPEN_ERROR_BEHAVIOR_STOPPED;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_BEHAVIOR, 2U, &value,
                    sizeof(value)) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(canopen_slave_emcy_report(&g_slave, &emcy) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_STOPPED);

    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_RESET_COMM) == 0);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    length = sizeof(value);
    value = 0xFFU;
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_BEHAVIOR, 2U, &value,
                    &length) == 0);
    TEST_ASSERT(value == CANOPEN_ERROR_BEHAVIOR_PRE_OP);

    value = CANOPEN_ERROR_BEHAVIOR_NO_CHANGE;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_BEHAVIOR, 2U, &value,
                    sizeof(value)) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(canopen_slave_emcy_report(&g_slave, &emcy) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_OPERATIONAL);
    value = 3U;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_BEHAVIOR, 2U, &value,
                    sizeof(value)) == EINVAL);
    return true;
}

/// @brief 验证活动的通信对象要求"先禁用再改 ID"。
static bool test_cob_id_write_sequence(void)
{
    uint32_t value;
    uint32_t length;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());

    value = CPU_TO_LE32(CANOPEN_SYNC_FLAG_PRODUCER | 0x81U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SYNC_COB_ID, 0U, &value,
                    sizeof(value)) == EINVAL);
    value = CPU_TO_LE32(0x80U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SYNC_COB_ID, 0U, &value,
                    sizeof(value)) == 0);
    value = CPU_TO_LE32(0x81U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SYNC_COB_ID, 0U, &value,
                    sizeof(value)) == 0);
    value = CPU_TO_LE32(CANOPEN_SYNC_FLAG_PRODUCER | 0x81U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SYNC_COB_ID, 0U, &value,
                    sizeof(value)) == 0);

    value = CPU_TO_LE32(CANOPEN_TIME_FLAG_CONSUMER |
                        CANOPEN_TIME_FLAG_PRODUCER | 0x500U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TIME_COB_ID, 0U, &value,
                    sizeof(value)) == EINVAL);
    value = CPU_TO_LE32(0x100U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TIME_COB_ID, 0U, &value,
                    sizeof(value)) == 0);
    value = CPU_TO_LE32(0x500U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TIME_COB_ID, 0U, &value,
                    sizeof(value)) == 0);
    value = CPU_TO_LE32(CANOPEN_TIME_FLAG_CONSUMER |
                        CANOPEN_TIME_FLAG_PRODUCER | 0x500U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TIME_COB_ID, 0U, &value,
                    sizeof(value)) == 0);

    value = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x82U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_COB_ID, 0U, &value,
                    sizeof(value)) == EINVAL);
    value = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x81U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_COB_ID, 0U, &value,
                    sizeof(value)) == 0);
    value = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x82U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_COB_ID, 0U, &value,
                    sizeof(value)) == 0);
    value = CPU_TO_LE32(0x82U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_EMCY_COB_ID, 0U, &value,
                    sizeof(value)) == 0);

    value = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x182U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 1U, &value,
                    sizeof(value)) == EINVAL);
    value = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x181U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 1U, &value,
                    sizeof(value)) == 0);
    value = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x182U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 1U, &value,
                    sizeof(value)) == 0);
    value = CPU_TO_LE32(0x182U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 1U, &value,
                    sizeof(value)) == 0);

    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_RESET_COMM) == 0);
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_SYNC_COB_ID, 0U, &value,
                    &length) == 0);
    TEST_ASSERT(LE32_TO_CPU(value) ==
                (CANOPEN_SYNC_FLAG_PRODUCER | 0x80U));
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_TIME_COB_ID, 0U, &value,
                    &length) == 0);
    TEST_ASSERT(LE32_TO_CPU(value) ==
                (CANOPEN_TIME_FLAG_CONSUMER | CANOPEN_TIME_FLAG_PRODUCER |
                 0x100U));
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 1U, &value,
                    &length) == 0);
    TEST_ASSERT(LE32_TO_CPU(value) == 0x181U);
    return true;
}

#if CANOPEN_SLAVE_SDO_SERVER_MAX > 1U
/// @brief 验证额外的 SDO 通道同样要求"先禁用再改 ID"。
static bool test_sdo_parameter_rules(void)
{
    static const struct canopen_sdo_server_config servers[] = {
        {.request_cob_id = 0x601U,
         .response_cob_id = 0x581U,
         .client_node_id = 0U},
        {.request_cob_id = CANOPEN_COB_FLAG_INVALID | 0x680U,
         .response_cob_id = CANOPEN_COB_FLAG_INVALID | 0x681U,
         .client_node_id = 2U}};
    struct canopen_slave_config config = {
        .node_id = 1U,
        .identity = {.highest_subindex = 1U, .vendor_id = 1U},
        .sync_cob_id = 0x80U,
        .time_cob_id = 0x100U,
        .emcy_cob_id = 0x81U,
        .sdo_servers = servers,
        .sdo_server_count = 2U,
        .on_send = _test_noop_slave_send};
    uint32_t value;
    uint32_t length = sizeof(value);

    _test_state_reset();
    TEST_ASSERT(canopen_slave_init(&g_slave, &config) == 0);
    value = 0U;
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE + 1U, 0U,
                    &value, &length) == 0);
    TEST_ASSERT((uint8_t)value == 3U);
    value = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x682U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE + 1U, 1U,
                    &value, sizeof(value)) == 0);
    value = CPU_TO_LE32(0x682U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE + 1U, 1U,
                    &value, sizeof(value)) == 0);
    value = CPU_TO_LE32(0x683U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE + 1U, 2U,
                    &value, sizeof(value)) == 0);
    value = CPU_TO_LE32(0x684U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE + 1U, 1U,
                    &value, sizeof(value)) == EINVAL);
    value = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x683U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE + 1U, 2U,
                    &value, sizeof(value)) == 0);
    value = CPU_TO_LE32(0x684U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE + 1U, 1U,
                    &value, sizeof(value)) == 0);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE + 1U, 2U,
                    &value, sizeof(value)) == EINVAL);
    value = 0U;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_SDO_SERVER_BASE + 1U, 3U,
                    &value, 1U) == EINVAL);
    return true;
}
#endif

/// @brief 验证 PDO 重新映射要求遵循标准的禁用顺序。
static bool test_pdo_dynamic_mapping(void)
{
    uint32_t cob_id;
    uint8_t mapping_count;
    const uint8_t mapping[4] = {32U, 0U, 0U, 0x20U};
    const uint8_t invalid_mapping[4] = {16U, 0U, 0U, 0x20U};

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    mapping_count = 0U;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_MAP_BASE, 0U,
                    &mapping_count, sizeof(mapping_count)) == EPERM);
    cob_id = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x181U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 1U, &cob_id,
                    sizeof(cob_id)) == 0);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_MAP_BASE, 0U,
                    &mapping_count, sizeof(mapping_count)) == 0);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_MAP_BASE, 1U, mapping,
                    sizeof(mapping)) == 0);
    mapping_count = 1U;
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_MAP_BASE, 1U,
                    invalid_mapping, sizeof(invalid_mapping)) == 0);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_MAP_BASE, 0U,
                    &mapping_count, sizeof(mapping_count)) == EINVAL);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_MAP_BASE, 1U, mapping,
                    sizeof(mapping)) == 0);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_MAP_BASE, 0U,
                    &mapping_count, sizeof(mapping_count)) == 0);
    cob_id = CPU_TO_LE32(0x181U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 1U, &cob_id,
                    sizeof(cob_id)) == 0);
    return true;
}

/// @brief 验证加速 SDO 上传与下载。
static bool test_sdo_expedited(void)
{
    uint32_t download = CPU_TO_LE32(0x89ABCDEFUL);
    uint32_t upload = 0U;
    struct canopen_sdo_transfer transfer;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    transfer = (struct canopen_sdo_transfer){
        .channel = 0U,
        .index = 0x2000U,
        .subindex = 0U,
        .mode = CANOPEN_SDO_MODE_AUTO,
        .data = &download,
        .size = sizeof(download)};
    TEST_ASSERT(canopen_master_sdo_download(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_complete_count == 1U);
    TEST_ASSERT(g_sdo_result.error == 0);
    TEST_ASSERT(g_scalar == 0x89ABCDEFUL);
    transfer.data = &upload;
    TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_complete_count == 2U);
    TEST_ASSERT(g_sdo_result.error == 0);
    TEST_ASSERT(LE32_TO_CPU(upload) == 0x89ABCDEFUL);
    return true;
}

/// @brief 验证分段式 DOMAIN 上传与下载。
static bool test_sdo_segmented(void)
{
    uint8_t download[31];
    uint8_t upload[31] = {0};
    struct canopen_sdo_transfer transfer;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    for (uint32_t index = 0U; index < sizeof(download); index++)
    {
        download[index] = (uint8_t)(index * 3U + 1U);
        g_upload_source[index] = (uint8_t)(0xF0U - index);
    }
    g_upload_source_length = sizeof(upload);
    transfer = (struct canopen_sdo_transfer){
        .channel = 0U,
        .index = 0x2001U,
        .subindex = 0U,
        .mode = CANOPEN_SDO_MODE_SEGMENTED,
        .data = download,
        .size = sizeof(download)};
    TEST_ASSERT(canopen_master_sdo_download(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_result.error == 0);
    TEST_ASSERT(g_domain_length == sizeof(download));
    TEST_ASSERT(memcmp(g_domain, download, sizeof(download)) == 0);
    transfer.data = upload;
    transfer.size = sizeof(upload);
    TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_result.error == 0);
    TEST_ASSERT(g_sdo_result.transferred == sizeof(upload));
    TEST_ASSERT(memcmp(upload, g_upload_source, sizeof(upload)) == 0);
    return true;
}

/// @brief 验证带 CRC 的块传输 DOMAIN 上传与下载。
static bool test_sdo_block(void)
{
    uint8_t download[1000];
    uint8_t upload[1000] = {0};
    struct canopen_sdo_transfer transfer;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    for (uint32_t index = 0U; index < sizeof(download); index++)
    {
        download[index] = (uint8_t)(index ^ (index >> 3U));
        g_upload_source[index] = (uint8_t)(index * 7U + 5U);
    }
    g_upload_source_length = sizeof(upload);
    transfer = (struct canopen_sdo_transfer){
        .channel = 0U,
        .index = 0x2001U,
        .subindex = 0U,
        .mode = CANOPEN_SDO_MODE_BLOCK,
        .data = download,
        .size = sizeof(download),
        .crc_enabled = true};
    TEST_ASSERT(canopen_master_sdo_download(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_result.error == 0);
    TEST_ASSERT(g_domain_length == sizeof(download));
    TEST_ASSERT(memcmp(g_domain, download, sizeof(download)) == 0);
    transfer.data = upload;
    transfer.size = sizeof(upload);
    TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_result.error == 0);
    TEST_ASSERT(g_sdo_result.transferred == sizeof(upload));
    TEST_ASSERT(memcmp(upload, g_upload_source, sizeof(upload)) == 0);
    return true;
}

/// @brief 验证块上传在达到请求阈值时切换为普通上传。
static bool test_sdo_block_protocol_switch(void)
{
    struct canopen_frame request = {
        .id = CANOPEN_COB_ID_SDO_RX_BASE + 1U,
        .dlc = CANOPEN_CAN_DATA_SIZE};
    uint8_t segmented_upload[8] = {0};
    uint32_t upload = 0U;
    struct canopen_sdo_transfer transfer = {
        .channel = 0U,
        .index = 0x2000U,
        .subindex = 0U,
        .mode = CANOPEN_SDO_MODE_BLOCK,
        .data = &upload,
        .size = sizeof(upload),
        .protocol_switch_threshold = sizeof(upload)};

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    g_scalar = 0x12345678UL;
    TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_result.error == 0);
    TEST_ASSERT(g_sdo_result.mode == CANOPEN_SDO_MODE_EXPEDITED);
    TEST_ASSERT(LE32_TO_CPU(upload) == g_scalar);
    TEST_ASSERT(!g_slave.sdo_servers[0].active);

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    for (uint8_t index = 0U; index < sizeof(segmented_upload); index++)
    {
        g_upload_source[index] = (uint8_t)(index + 1U);
    }
    g_upload_source_length = sizeof(segmented_upload);
    transfer.index = 0x2001U;
    transfer.data = segmented_upload;
    transfer.size = sizeof(segmented_upload);
    transfer.protocol_switch_threshold = sizeof(segmented_upload);
    TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_result.error == 0);
    TEST_ASSERT(g_sdo_result.mode == CANOPEN_SDO_MODE_SEGMENTED);
    TEST_ASSERT(g_sdo_result.transferred == sizeof(segmented_upload));
    TEST_ASSERT(memcmp(segmented_upload, g_upload_source,
                       sizeof(segmented_upload)) == 0);

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    g_route_slave_to_master = false;
    U8_SET_FIELD(request.payload.sdo.command, 0U, 3U, 5U);
    request.payload.sdo.index_le = CPU_TO_LE16(0x2000U);
    request.payload.sdo.subindex = 0U;
    request.payload.sdo.data[0] = CANOPEN_SDO_BLOCK_SIZE_MAX;
    request.payload.sdo.data[1] = 3U;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &request) == 0);
    TEST_ASSERT(U8_GET_FIELD(g_last_slave_frame.payload.sdo.command, 0U, 3U) ==
                6U);
    TEST_ASSERT(g_slave.sdo_servers[0].active);
    TEST_ASSERT(g_slave.sdo_servers[0].mode == CANOPEN_SDO_MODE_BLOCK);
    return true;
}

/// @brief 验证零长度的分段式与块传输 DOMAIN 传输。
static bool test_sdo_zero_length(void)
{
    struct canopen_sdo_transfer transfer = {
        .channel = 0U,
        .index = 0x2001U,
        .subindex = 0U,
        .mode = CANOPEN_SDO_MODE_SEGMENTED,
        .data = NULL,
        .size = 0U};

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_master_sdo_download(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_complete_count == 1U);
    TEST_ASSERT(g_sdo_result.error == 0 && g_sdo_result.transferred == 0U);
    TEST_ASSERT(g_domain_length == 0U);
    TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_complete_count == 2U);
    TEST_ASSERT(g_sdo_result.error == 0 && g_sdo_result.transferred == 0U);
    transfer.mode = CANOPEN_SDO_MODE_BLOCK;
    transfer.crc_enabled = true;
    TEST_ASSERT(canopen_master_sdo_download(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_complete_count == 3U);
    TEST_ASSERT(g_sdo_result.error == 0 && g_domain_length == 0U);
    TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_complete_count == 4U);
    TEST_ASSERT(g_sdo_result.error == 0 && g_sdo_result.transferred == 0U);
    return true;
}

/// @brief 验证块传输能够恢复每一种非终止性序号缺失。
static bool test_sdo_block_retransmission(void)
{
    uint8_t download[100];
    uint8_t upload[100] = {0};
    struct canopen_sdo_transfer transfer;

    for (uint8_t dropped = 1U; dropped < 15U; dropped++)
    {
        _test_state_reset();
        TEST_ASSERT(_test_pair_init());
        TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
        for (uint32_t index = 0U; index < sizeof(download); index++)
        {
            download[index] = (uint8_t)(index * 11U + 3U);
            g_upload_source[index] = (uint8_t)(index * 13U + 7U);
        }
        (void)memset(upload, 0, sizeof(upload));
        g_upload_source_length = sizeof(upload);
        transfer = (struct canopen_sdo_transfer){
            .channel = 0U,
            .index = 0x2001U,
            .subindex = 0U,
            .mode = CANOPEN_SDO_MODE_BLOCK,
            .data = download,
            .size = sizeof(download),
            .crc_enabled = true};
        g_drop_download_sequence = dropped;
        TEST_ASSERT(canopen_master_sdo_download(&g_master, &transfer) == 0);
        TEST_ASSERT(g_drop_download_sequence == 0U);
        TEST_ASSERT(g_sdo_result.error == 0);
        TEST_ASSERT(g_domain_length == sizeof(download));
        TEST_ASSERT(memcmp(g_domain, download, sizeof(download)) == 0);
        transfer.data = upload;
        transfer.size = sizeof(upload);
        g_drop_upload_sequence = dropped;
        TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
        TEST_ASSERT(g_drop_upload_sequence == 0U);
        TEST_ASSERT(g_sdo_result.error == 0);
        TEST_ASSERT(g_sdo_result.transferred == sizeof(upload));
        TEST_ASSERT(memcmp(upload, g_upload_source, sizeof(upload)) == 0);
    }
    return true;
}

/// @brief 验证已映射的异步与同步 PDO 路径。
static bool test_pdo_sync(void)
{
    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    g_scalar = 0x10203040UL;
    TEST_ASSERT(canopen_slave_tpdo_request(&g_slave, 1U) == 0);
    TEST_ASSERT(g_master_pdo_value == g_scalar);
    g_master_rpdo_value = 0x55667788UL;
    TEST_ASSERT(canopen_master_rpdo_request(&g_master, 1U) == 0);
    TEST_ASSERT(g_scalar == g_master_rpdo_value);
    g_scalar = 0xA1B2C3D4UL;
    TEST_ASSERT(canopen_slave_sync_send(&g_slave) == 0);
    TEST_ASSERT(g_master_pdo_value == g_scalar);
    TEST_ASSERT(g_sync_count == 1U);
    TEST_ASSERT(g_last_sync_counter == 1U);
    return true;
}

/// @brief 验证类型 252 的 TPDO 在 SYNC 时采样、在 RTR 时发送。
static bool test_tpdo_sync_rtr(void)
{
    struct canopen_frame rtr = {.id = 0x281U, .rtr = 1U, .dlc = 0U};
    uint32_t cob_id;
    uint32_t sends_before;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    g_slave.tpdos[1].config.transmission_type = 252U;
    g_master.tpdos[1].config.transmission_type = 252U;
    sends_before = g_slave_send_count;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &rtr) == 0);
    TEST_ASSERT(g_slave_send_count == sends_before);

    g_scalar = 0x11223344UL;
    TEST_ASSERT(canopen_slave_sync_send(&g_slave) == 0);
    TEST_ASSERT(g_slave.tpdos[1].sync_sample_ready);
    sends_before = g_slave_send_count;
    g_scalar = 0x55667788UL;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &rtr) == 0);
    TEST_ASSERT(g_slave_send_count == sends_before + 1U);
    TEST_ASSERT(g_master_pdo_value == 0x11223344UL);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &rtr) == 0);
    TEST_ASSERT(g_master_pdo_value == 0x11223344UL);

    TEST_ASSERT(canopen_slave_sync_send(&g_slave) == 0);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &rtr) == 0);
    TEST_ASSERT(g_master_pdo_value == 0x55667788UL);

    cob_id = CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | 0x281U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE + 1U, 1U,
                    &cob_id, sizeof(cob_id)) == 0);
    TEST_ASSERT(!g_slave.tpdos[1].sync_sample_ready);
    g_scalar = 0xAABBCCDDUL;
    TEST_ASSERT(canopen_slave_sync_send(&g_slave) == 0);
    TEST_ASSERT(!g_slave.tpdos[1].sync_sample_ready);
    cob_id = CPU_TO_LE32(0x281U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE + 1U, 1U,
                    &cob_id, sizeof(cob_id)) == 0);
    sends_before = g_slave_send_count;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &rtr) == 0);
    TEST_ASSERT(g_slave_send_count == sends_before);
    TEST_ASSERT(canopen_slave_sync_send(&g_slave) == 0);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &rtr) == 0);
    TEST_ASSERT(g_master_pdo_value == 0xAABBCCDDUL);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_STOP) == 0);
    TEST_ASSERT(!g_slave.tpdos[1].sync_sample_ready);
    return true;
}

/// @brief 验证 EMCY、TIME、心跳超时与 guarding 响应路径。
static bool test_auxiliary_services(void)
{
    struct canopen_emcy emcy = {
        .error_code = 0x2310U,
        .error_register = 0x05U,
        .vendor = {1U, 2U, 3U, 4U, 5U}};
    struct canopen_remote_node_state state;
    struct canopen_frame guarding = {0};
    uint32_t history = 0U;
    uint32_t history_length = sizeof(history);
    uint64_t timestamp = 86400000ULL * 10ULL + 12345ULL;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_HISTORY, 1U, &history,
                    &history_length) == EINVAL);
    TEST_ASSERT(canopen_slave_emcy_report(&g_slave, &emcy) == 0);
    TEST_ASSERT(g_emcy_count == 1U);
    TEST_ASSERT(g_last_emcy_node == 1U);
    TEST_ASSERT(g_last_emcy.error_code == emcy.error_code);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_ERROR_HISTORY, 1U, &history,
                    &history_length) == 0);
    TEST_ASSERT(history_length == sizeof(history));
    TEST_ASSERT(LE32_TO_CPU(history) == 0x01052310UL);
    TEST_ASSERT(canopen_slave_time_send(&g_slave, timestamp) == 0);
    TEST_ASSERT(g_time_count == 1U);
    TEST_ASSERT(g_last_time == timestamp);
    TEST_ASSERT(canopen_master_node_state_get(&g_master, 1U, &state));
    TEST_ASSERT(state.booted && !state.alive);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 2000U) == 0);
    TEST_ASSERT(canopen_master_node_state_get(&g_master, 1U, &state));
    TEST_ASSERT(state.alive);
    TEST_ASSERT(canopen_master_poll(&g_master, 6000U) == 0);
    TEST_ASSERT(canopen_master_node_state_get(&g_master, 1U, &state));
    TEST_ASSERT(!state.alive);
    guarding.id = 0x701U;
    guarding.ide = 0U;
    guarding.rtr = 1U;
    guarding.dlc = 0U;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &guarding) == 0);
    return true;
}

/// @brief 验证启动报文不会启动心跳超时监控。
static bool test_heartbeat_bootup_monitoring(void)
{
    struct canopen_frame frame = {
        .id = CANOPEN_COB_ID_HEARTBEAT_BASE + 2U,
        .dlc = 1U,
        .payload.heartbeat = {.state = CANOPEN_NMT_STATE_INITIALIZING}};
    struct canopen_remote_node_state state;
    uint32_t notifications;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);

    TEST_ASSERT(canopen_master_node_state_get(&g_master, 1U, &state));
    TEST_ASSERT(state.booted && !state.alive);
    notifications = g_node_state_count;
    TEST_ASSERT(canopen_master_poll(&g_master, 5000U) == 0);
    TEST_ASSERT(canopen_master_node_state_get(&g_master, 1U, &state));
    TEST_ASSERT(state.booted && !state.alive);
    TEST_ASSERT(g_node_state_count == notifications);

    frame.id = CANOPEN_COB_ID_HEARTBEAT_BASE + 1U;
    frame.payload.heartbeat.state = CANOPEN_NMT_STATE_PRE_OP;
    TEST_ASSERT(canopen_master_recv(&g_master, &frame) == 0);
    TEST_ASSERT(canopen_master_node_state_get(&g_master, 1U, &state));
    TEST_ASSERT(state.alive);
    TEST_ASSERT(canopen_master_poll(&g_master, 4999U) == 0);
    TEST_ASSERT(canopen_master_node_state_get(&g_master, 1U, &state));
    TEST_ASSERT(state.alive);
    TEST_ASSERT(canopen_master_poll(&g_master, 1U) == 0);
    TEST_ASSERT(canopen_master_node_state_get(&g_master, 1U, &state));
    TEST_ASSERT(!state.alive);

    frame.id = CANOPEN_COB_ID_HEARTBEAT_BASE + 2U;
    frame.payload.heartbeat.state = CANOPEN_NMT_STATE_INITIALIZING;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(canopen_slave_node_state_get(&g_slave, 2U, &state));
    TEST_ASSERT(state.booted && !state.alive);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 7000U) == 0);
    TEST_ASSERT(canopen_slave_node_state_get(&g_slave, 2U, &state));
    TEST_ASSERT(!state.alive);
    TEST_ASSERT(g_emcy_count == 0U);

    frame.payload.heartbeat.state = CANOPEN_NMT_STATE_OPERATIONAL;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(canopen_slave_node_state_get(&g_slave, 2U, &state));
    TEST_ASSERT(state.alive);
    frame.payload.heartbeat.state = CANOPEN_NMT_STATE_INITIALIZING;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(canopen_slave_node_state_get(&g_slave, 2U, &state));
    TEST_ASSERT(state.booted && !state.alive);
    TEST_ASSERT(g_emcy_count == 1U);
    TEST_ASSERT(g_last_emcy.error_code == 0x8130U);
    return true;
}

/// @brief 验证 NMT Stop 与复位会终止活动的 SDO 及待处理的 PDO 状态。
static bool test_nmt_service_termination(void)
{
    struct canopen_frame frame = {
        .id = CANOPEN_COB_ID_SDO_RX_BASE + 1U,
        .dlc = CANOPEN_CAN_DATA_SIZE};
    uint32_t size_le = CPU_TO_LE32(31U);
    uint32_t sends_before;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    U8_SET_FIELD(frame.payload.sdo.command, 0U, 3U, 1U);
    U8_SET_FIELD(frame.payload.sdo.command, 7U, 1U, 1U);
    frame.payload.sdo.index_le = CPU_TO_LE16(0x2001U);
    frame.payload.sdo.subindex = 0U;
    (void)memcpy(frame.payload.sdo.data, &size_le, sizeof(size_le));
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(g_slave.sdo_servers[0].active);
    g_slave.tpdos[0].event_pending = true;
    g_slave.tpdos[0].sync_window_pending = true;
    g_slave.rpdos[0].received_pending = true;
    g_slave.rpdos[0].data_length = 4U;
    g_slave.sync_window_open = true;
    sends_before = g_slave_send_count;
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_STOP) == 0);
    TEST_ASSERT(g_od_abort_count == 1U);
    TEST_ASSERT(!g_slave.sdo_servers[0].active);
    TEST_ASSERT(!g_slave.tpdos[0].event_pending);
    TEST_ASSERT(!g_slave.tpdos[0].sync_window_pending);
    TEST_ASSERT(!g_slave.rpdos[0].received_pending);
    TEST_ASSERT(g_slave.rpdos[0].data_length == 0U);
    TEST_ASSERT(!g_slave.sync_window_open);
    TEST_ASSERT(g_slave_send_count == sends_before);

    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(g_slave.sdo_servers[0].active);
    sends_before = g_slave_send_count;
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_RESET_COMM) == 0);
    TEST_ASSERT(g_od_abort_count == 2U);
    TEST_ASSERT(!g_slave.sdo_servers[0].active);
    TEST_ASSERT(g_slave_send_count == sends_before);

    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(g_slave.sdo_servers[0].active);
    TEST_ASSERT(canopen_slave_on_busoff(&g_slave) == 0);
    TEST_ASSERT(g_od_abort_count == 3U);
    TEST_ASSERT(!g_slave.sdo_servers[0].active);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_PRE_OP);
    return true;
}

/// @brief 验证在发送被阻塞期间 EMCY 仅保留最新取值。
static bool test_emcy_deferred(void)
{
    struct canopen_emcy first = {
        .error_code = 0x1111U, .error_register = 0x01U};
    struct canopen_emcy second = {
        .error_code = 0x2222U, .error_register = 0x11U};
    struct canopen_emcy inhibited = {
        .error_code = 0x3333U, .error_register = 0x11U};
    uint32_t sends_before;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_STOP) == 0);
    sends_before = g_slave_send_count;
    TEST_ASSERT(canopen_slave_emcy_report(&g_slave, &first) == 0);
    TEST_ASSERT(canopen_slave_emcy_report(&g_slave, &second) == 0);
    TEST_ASSERT(g_slave_send_count == sends_before);
    TEST_ASSERT(g_emcy_count == 0U);
    TEST_ASSERT(g_slave.pending_emcy.pending);
    TEST_ASSERT(g_slave.pending_emcy.value.error_code == second.error_code);
    TEST_ASSERT(g_slave.error_register == second.error_register);
    TEST_ASSERT(g_slave.emcy_history_count == 2U);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(!g_slave.pending_emcy.pending);
    TEST_ASSERT(g_emcy_count == 1U);
    TEST_ASSERT(g_last_emcy.error_code == second.error_code);

    g_slave.communication.emcy_inhibit_100us = 10U;
    TEST_ASSERT(canopen_slave_emcy_report(&g_slave, &inhibited) == 0);
    TEST_ASSERT(g_slave.pending_emcy.pending);
    TEST_ASSERT(g_emcy_count == 1U);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 999U) == 0);
    TEST_ASSERT(g_emcy_count == 1U);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 1U) == 0);
    TEST_ASSERT(g_emcy_count == 2U);
    TEST_ASSERT(g_last_emcy.error_code == inhibited.error_code);
    return true;
}

/// @brief 验证 PDO 与 SYNC 长度故障会发出标准的通信 EMCY 码。
static bool test_pdo_sync_error_reporting(void)
{
    struct canopen_frame rpdo = {.id = 0x201U};
    struct canopen_frame sync = {.id = CANOPEN_COB_ID_SYNC_DEFAULT};
    struct canopen_frame tpdo = {.id = 0x181U, .dlc = 5U};
    uint32_t value_le = CPU_TO_LE32(0x89ABCDEFUL);

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    g_slave.communication.communication_error_behavior =
        CANOPEN_ERROR_BEHAVIOR_NO_CHANGE;

    rpdo.dlc = 3U;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &rpdo) == 0);
    TEST_ASSERT(g_scalar == 0U);
    TEST_ASSERT(g_slave_pdo_count == 0U);
    TEST_ASSERT(g_emcy_count == 1U);
    TEST_ASSERT(g_last_emcy.error_code == 0x8210U);

    rpdo.dlc = 5U;
    (void)memcpy(rpdo.payload.bytes, &value_le, sizeof(value_le));
    rpdo.payload.bytes[4] = 0xA5U;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &rpdo) == 0);
    TEST_ASSERT(g_scalar == 0x89ABCDEFUL);
    TEST_ASSERT(g_slave_pdo_count == 1U);
    TEST_ASSERT(g_emcy_count == 2U);
    TEST_ASSERT(g_last_emcy.error_code == 0x8220U);

    sync.dlc = 0U;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &sync) == 0);
    TEST_ASSERT(g_sync_count == 0U);
    TEST_ASSERT(g_emcy_count == 3U);
    TEST_ASSERT(g_last_emcy.error_code == 0x8240U);
    sync.dlc = 1U;
    sync.payload.sync.counter = 0U;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &sync) == 0);
    TEST_ASSERT(g_sync_count == 0U);
    TEST_ASSERT(g_emcy_count == 3U);

    g_master.tpdos[0].config.mapping[0].bit_length = 32U;
    g_master.tpdos[0].config.mapping_count = 1U;
    (void)memcpy(tpdo.payload.bytes, &value_le, sizeof(value_le));
    tpdo.payload.bytes[4] = 0x5AU;
    TEST_ASSERT(canopen_master_recv(&g_master, &tpdo) == 0);
    TEST_ASSERT(g_master_pdo_value == 0x89ABCDEFUL);

    g_slave.tpdos[0].config.transmission_type = 0U;
    g_slave.tpdos[0].config.inhibit_time_100us = 10U;
    g_slave.tpdos[0].inhibit_elapsed_100us = 0U;
    TEST_ASSERT(canopen_slave_tpdo_request(&g_slave, 1U) == 0);
    TEST_ASSERT(canopen_slave_sync_send(&g_slave) == 0);
    TEST_ASSERT(g_slave.tpdos[0].sync_window_pending);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 500U) == 0);
    TEST_ASSERT(!g_slave.tpdos[0].event_pending);
    TEST_ASSERT(!g_slave.tpdos[0].sync_window_pending);
    TEST_ASSERT(g_emcy_count == 4U);
    TEST_ASSERT(g_last_emcy.error_code == 0x8200U);

    g_slave.rpdos[0].config.transmission_type = 1U;
    rpdo.dlc = 4U;
    value_le = CPU_TO_LE32(0x12345678UL);
    (void)memcpy(rpdo.payload.bytes, &value_le, sizeof(value_le));
    TEST_ASSERT(canopen_slave_recv(&g_slave, &rpdo) == 0);
    TEST_ASSERT(g_scalar == 0x89ABCDEFUL);
    TEST_ASSERT(g_emcy_count == 5U);
    TEST_ASSERT(g_last_emcy.error_code == 0x8200U);
    return true;
}

/// @brief 验证对外 SDO 长度保护、初始化门控与零长度对象字典访问。
static bool test_external_protocol_boundaries(void)
{
    struct canopen_frame frame = {
        .id = CANOPEN_COB_ID_SDO_RX_BASE + 1U,
        .dlc = CANOPEN_CAN_DATA_SIZE};
    uint32_t length = 0U;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    g_upload_source_length = 8U;
    U8_SET_FIELD(frame.payload.sdo.command, 0U, 3U,
                 1U);
    frame.payload.sdo.index_le = CPU_TO_LE16(0x2001U);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(!g_slave.sdo_servers[0].active);
    frame = (struct canopen_frame){
        .id = CANOPEN_COB_ID_SYNC_DEFAULT,
        .dlc = 1U,
        .payload.sync = {.counter = 1U}};
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(g_slave.sync_counter == 0U);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(g_slave.sync_counter == 1U);
    TEST_ASSERT(canopen_slave_sync_send(&g_slave) == 0);

    g_upload_source_length = 0U;
    TEST_ASSERT(canopen_slave_od_read(&g_slave, 0x2001U, 0U, NULL,
                                      &length) == 0);
    TEST_ASSERT(length == 0U);
    TEST_ASSERT(canopen_slave_od_write(&g_slave, 0x2001U, 0U, NULL, 0U) ==
                0);

    frame = (struct canopen_frame){
        .id = CANOPEN_COB_ID_SDO_RX_BASE + 1U,
        .dlc = CANOPEN_CAN_DATA_SIZE};
    U8_SET_FIELD(frame.payload.sdo.command, 0U, 3U, 1U);
    U8_SET_FIELD(frame.payload.sdo.command, 4U, 2U, 1U);
    U8_SET_FIELD(frame.payload.sdo.command, 6U, 1U, 1U);
    frame.payload.sdo.index_le = CPU_TO_LE16(0x2000U);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(!g_slave.sdo_servers[0].active);
    TEST_ASSERT(g_scalar == 0U);

    (void)memset(frame.payload.bytes, 0, sizeof(frame.payload.bytes));
    U8_SET_FIELD(frame.payload.sdo.command, 0U, 3U, 1U);
    frame.payload.sdo.index_le = CPU_TO_LE16(0x2000U);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(g_slave.sdo_servers[0].active);
    (void)memset(frame.payload.bytes, 0x5A, sizeof(frame.payload.bytes));
    frame.payload.sdo_segment.command = 0U;
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(!g_slave.sdo_servers[0].active);
    TEST_ASSERT(g_scalar == 0U);

    g_upload_source_length = 4U;
    (void)memset(frame.payload.bytes, 0, sizeof(frame.payload.bytes));
    U8_SET_FIELD(frame.payload.sdo.command, 0U, 3U, 6U);
    frame.payload.sdo.index_le = CPU_TO_LE16(0x2001U);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(g_slave.sdo_servers[0].active);
    (void)memset(frame.payload.bytes, 0xA5, sizeof(frame.payload.bytes));
    frame.payload.bytes[0] = 0U;
    U8_SET_FIELD(frame.payload.bytes[0], 1U, 7U, 1U);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(!g_slave.sdo_servers[0].active);
    TEST_ASSERT(g_domain_length == 0U);
    return true;
}

/// @brief 验证最大心跳时序与重复的节点保护请求。
static bool test_timer_and_guarding_boundaries(void)
{
    static const struct canopen_guarding_consumer_config guarding[] = {
        {.node_id = 1U, .guard_time_ms = 10U, .life_time_factor = 3U}};
    struct canopen_slave_config slave_config = {
        .node_id = 1U,
        .identity = {.highest_subindex = 1U, .vendor_id = 1U},
        .sync_cob_id = 0x80U,
        .time_cob_id = 0x100U,
        .emcy_cob_id = 0x81U,
        .heartbeat_producer_ms = UINT16_MAX,
        .on_send = _test_slave_send};
    struct canopen_master_config master_config = {
        .sync_cob_id = 0x80U,
        .time_cob_id = 0x100U,
        .guarding_consumers = guarding,
        .guarding_consumer_count = 1U,
        .on_send = _test_master_send,
        .on_node_state = _test_master_node};
    struct canopen_remote_node_state state;
    uint16_t value16;

    _test_state_reset();
    g_route_slave_to_master = false;
    TEST_ASSERT(canopen_slave_init(&g_slave, &slave_config) == 0);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(g_slave_send_count == 1U);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 65000000U) == 0);
    TEST_ASSERT(g_slave_send_count == 1U);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 1000000U) == 0);
    TEST_ASSERT(g_slave_send_count == 2U);
    value16 = CPU_TO_LE16(10U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_GUARD_TIME, 0U, &value16,
                    sizeof(value16)) == EINVAL);

    slave_config.heartbeat_producer_ms = 0U;
    slave_config.guard_time_ms = 10U;
    slave_config.life_time_factor = 3U;
    TEST_ASSERT(canopen_slave_init(&g_slave, &slave_config) == 0);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(!g_slave.life_guard_active);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 30000U) == 0);
    TEST_ASSERT(!g_slave.life_guard_error);
    value16 = CPU_TO_LE16(1U);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_HEARTBEAT_PRODUCER, 0U,
                    &value16, sizeof(value16)) == EINVAL);

    g_master_send_count = 0U;
    TEST_ASSERT(canopen_master_init(&g_master, &master_config) == 0);
    g_route_master_to_slave = true;
    g_route_slave_to_master = true;
    TEST_ASSERT(canopen_master_poll(&g_master, 10000U) == 0);
    TEST_ASSERT(g_master_send_count == 1U);
    TEST_ASSERT(g_slave.life_guard_active);
    TEST_ASSERT(canopen_master_node_state_get(&g_master, 1U, &state));
    TEST_ASSERT(state.alive);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 29999U) == 0);
    TEST_ASSERT(!g_slave.life_guard_error);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 1U) == 0);
    TEST_ASSERT(g_slave.life_guard_error);
    TEST_ASSERT(canopen_master_poll(&g_master, 10000U) == 0);
    TEST_ASSERT(g_master_send_count == 2U);
    TEST_ASSERT(!g_slave.life_guard_error);

    slave_config.heartbeat_producer_ms = 1U;
    TEST_ASSERT(canopen_slave_init(&g_slave, &slave_config) == EINVAL);
    return true;
}

/// @brief 验证 SDO 超时清理与通道的立即复用。
static bool test_sdo_timeout(void)
{
    uint32_t upload = 0U;
    struct canopen_sdo_transfer transfer;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    g_route_master_to_slave = false;
    transfer = (struct canopen_sdo_transfer){
        .channel = 0U,
        .index = 0x2000U,
        .subindex = 0U,
        .mode = CANOPEN_SDO_MODE_AUTO,
        .data = &upload,
        .size = sizeof(upload),
        .timeout_ms = 2U};
    TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
    TEST_ASSERT(canopen_master_on_busoff(&g_master) == 0);
    TEST_ASSERT(g_sdo_complete_count == 1U);
    TEST_ASSERT(g_sdo_result.error == ENODEV);
    TEST_ASSERT(g_sdo_result.abort_code == CANOPEN_ABORT_NONE);
    TEST_ASSERT(!g_master.sdo_clients[0].active);
    TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
    TEST_ASSERT(canopen_master_poll(&g_master, 2000U) == 0);
    TEST_ASSERT(g_sdo_complete_count == 2U);
    TEST_ASSERT(g_sdo_result.error == ETIMEDOUT);
    g_route_master_to_slave = true;
    TEST_ASSERT(canopen_master_sdo_upload(&g_master, &transfer) == 0);
    TEST_ASSERT(g_sdo_complete_count == 3U);
    TEST_ASSERT(g_sdo_result.error == 0);
    return true;
}

/// @brief 验证 SDO 服务端超时会发出标准的超时 Abort。
static bool test_sdo_server_timeout(void)
{
    struct canopen_frame frame = {
        .id = CANOPEN_COB_ID_SDO_RX_BASE + 1U,
        .dlc = CANOPEN_CAN_DATA_SIZE};
    uint32_t size_le = CPU_TO_LE32(4U);
    uint32_t abort_le;
    uint32_t sends_before;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    g_slave.communication.heartbeat_producer_ms = 0U;
    g_slave.communication.sync_cycle_us = 0U;
    U8_SET_FIELD(frame.payload.sdo.command, 0U, 3U, 1U);
    U8_SET_FIELD(frame.payload.sdo.command, 7U, 1U, 1U);
    frame.payload.sdo.index_le = CPU_TO_LE16(0x2000U);
    (void)memcpy(frame.payload.sdo.data, &size_le, sizeof(size_le));
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(g_slave.sdo_servers[0].active);

    sends_before = g_slave_send_count;
    TEST_ASSERT(canopen_slave_poll(&g_slave,
                                   (CANOPEN_SDO_TIMEOUT_MS - 1U) * 1000U) ==
                0);
    TEST_ASSERT(g_slave.sdo_servers[0].active);
    TEST_ASSERT(g_slave_send_count == sends_before);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 1000U) == 0);
    TEST_ASSERT(!g_slave.sdo_servers[0].active);
    TEST_ASSERT(g_od_abort_count == 1U);
    TEST_ASSERT(g_slave_send_count == sends_before + 1U);
    TEST_ASSERT(g_last_slave_frame.payload.sdo.command == 0x80U);
    TEST_ASSERT(LE16_TO_CPU(g_last_slave_frame.payload.sdo.index_le) ==
                0x2000U);
    (void)memcpy(&abort_le, g_last_slave_frame.payload.sdo.data,
                 sizeof(abort_le));
    TEST_ASSERT(LE32_TO_CPU(abort_le) ==
                (uint32_t)CANOPEN_ABORT_SDO_TIMEOUT);
    return true;
}

/// @brief 验证标识不符的 SDO Abort 无法取消一次传输。
static bool test_sdo_abort_identity(void)
{
    struct canopen_frame frame = {
        .id = CANOPEN_COB_ID_SDO_RX_BASE + 1U,
        .dlc = CANOPEN_CAN_DATA_SIZE};
    uint32_t abort_le = CPU_TO_LE32((uint32_t)CANOPEN_ABORT_GENERAL);
    uint32_t size_le = CPU_TO_LE32(31U);

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    U8_SET_FIELD(frame.payload.sdo.command, 0U, 3U,
                 1U);
    U8_SET_FIELD(frame.payload.sdo.command, 7U, 1U, 1U);
    frame.payload.sdo.index_le = CPU_TO_LE16(0x2001U);
    frame.payload.sdo.subindex = 0U;
    (void)memcpy(frame.payload.sdo.data, &size_le, sizeof(size_le));
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(g_slave.sdo_servers[0].active);
    (void)memset(&frame.payload, 0, sizeof(frame.payload));
    frame.payload.sdo.command = 0x80U;
    frame.payload.sdo.index_le = CPU_TO_LE16(0x2000U);
    frame.payload.sdo.subindex = 0U;
    (void)memcpy(frame.payload.sdo.data, &abort_le, sizeof(abort_le));
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(g_slave.sdo_servers[0].active);
    frame.payload.sdo.index_le = CPU_TO_LE16(0x2001U);
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(!g_slave.sdo_servers[0].active);
    TEST_ASSERT(g_od_abort_count == 1U);
    return true;
}

/// @brief 验证微秒定时器余量、SYNC 周期与窗口过期。
static bool test_poll_precision(void)
{
    uint32_t timestamp = 0U;
    uint32_t length = sizeof(timestamp);
    uint32_t sends_before_heartbeat;

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_master_nmt_send(&g_master, 1U,
                                        CANOPEN_NMT_CMD_START) == 0);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 1499U) == 0);
    TEST_ASSERT(g_sync_count == 0U);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 1U) == 0);
    TEST_ASSERT(g_sync_count == 1U);
    TEST_ASSERT(g_slave.sync_window_open);
    TEST_ASSERT(canopen_slave_poll(&g_slave, 499U) == 0);
    TEST_ASSERT(g_slave.sync_window_open);
    sends_before_heartbeat = g_slave_send_count;
    TEST_ASSERT(canopen_slave_poll(&g_slave, 1U) == 0);
    TEST_ASSERT(!g_slave.sync_window_open);
    TEST_ASSERT(g_slave_send_count > sends_before_heartbeat);
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_HIGH_RES_TIMESTAMP, 0U,
                    &timestamp, &length) == 0);
    TEST_ASSERT(LE32_TO_CPU(timestamp) == 2000U);
    return true;
}

/// @brief 验证重复监控的拒绝、动态生命周期与隔离性。
static bool test_configuration_and_isolation(void)
{
    static const struct canopen_heartbeat_consumer_config duplicate_nodes[] = {
        {.node_id = 3U, .timeout_ms = 10U},
        {.node_id = 3U, .timeout_ms = 20U}};
    static const struct canopen_emcy_consumer_config duplicate_emcy_nodes[] = {
        {.node_id = 3U, .cob_id = 0x83U},
        {.node_id = 3U, .cob_id = 0x84U}};
    struct canopen_slave first;
    struct canopen_slave second;
    struct canopen_slave invalid;
    struct canopen_slave_config first_config = {
        .node_id = 1U,
        .identity = {.highest_subindex = 1U, .vendor_id = 1U},
        .sync_cob_id = 0x80U,
        .time_cob_id = 0x100U,
        .emcy_cob_id = 0x81U,
        .on_send = _test_noop_slave_send};
    struct canopen_slave_config second_config = first_config;
    struct canopen_frame nmt = {
        .id = CANOPEN_COB_ID_NMT,
        .dlc = 2U,
        .payload.nmt = {.command = CANOPEN_NMT_CMD_START, .node_id = 1U}};
    canopen_slave_t dynamic;

    second_config.node_id = 2U;
    second_config.emcy_cob_id = 0x82U;
    (void)memset(&invalid, 0xA5, sizeof(invalid));
    first_config.heartbeat_consumers = duplicate_nodes;
    first_config.heartbeat_consumer_count = 2U;
    TEST_ASSERT(canopen_slave_init(&invalid, &first_config) == EINVAL);
    TEST_ASSERT(((const uint8_t *)&invalid)[0] == 0xA5U);
    first_config.heartbeat_consumers = NULL;
    first_config.heartbeat_consumer_count = 0U;
    first_config.emcy_consumers = duplicate_emcy_nodes;
    first_config.emcy_consumer_count = 2U;
    TEST_ASSERT(canopen_slave_init(&invalid, &first_config) == EINVAL);
    first_config.emcy_consumers = NULL;
    first_config.emcy_consumer_count = 0U;
    TEST_ASSERT(canopen_slave_init(&first, &first_config) == 0);
    TEST_ASSERT(canopen_slave_init(&second, &second_config) == 0);
    TEST_ASSERT(canopen_slave_poll(&first, 0U) == 0);
    TEST_ASSERT(canopen_slave_poll(&second, 0U) == 0);
    TEST_ASSERT(canopen_slave_recv(&first, &nmt) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&first) ==
                CANOPEN_NMT_STATE_OPERATIONAL);
    TEST_ASSERT(canopen_slave_nmt_state_get(&second) ==
                CANOPEN_NMT_STATE_PRE_OP);
    dynamic = canopen_slave_create(&first_config);
    TEST_ASSERT(dynamic != NULL);
    TEST_ASSERT(canopen_slave_delete(&dynamic) == 0);
    TEST_ASSERT(dynamic == NULL);
    return true;
}

/// @brief 验证 0x1018 identity 的强制与可选子索引。
static bool test_identity_object(void)
{
    struct canopen_slave slave;
    struct canopen_slave_config config = {
        .node_id = 1U,
        .identity = {.highest_subindex = 1U, .vendor_id = 1U},
        .sync_cob_id = 0x80U,
        .time_cob_id = 0x100U,
        .emcy_cob_id = 0x81U,
        .on_send = _test_noop_slave_send};
    uint32_t value = 0U;
    uint32_t length = 1U;

    TEST_ASSERT(canopen_slave_init(&slave, &config) == 0);
    TEST_ASSERT(canopen_slave_od_read(
                    &slave, CANOPEN_OD_INDEX_IDENTITY, 0U, &value,
                    &length) == 0);
    TEST_ASSERT(length == 1U && (uint8_t)value == 1U);
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &slave, CANOPEN_OD_INDEX_IDENTITY, 1U, &value,
                    &length) == 0);
    TEST_ASSERT(length == sizeof(value) && LE32_TO_CPU(value) == 1U);
    length = sizeof(value);
    TEST_ASSERT(canopen_slave_od_read(
                    &slave, CANOPEN_OD_INDEX_IDENTITY, 2U, &value,
                    &length) == ENOENT);

    config.identity.highest_subindex = 2U;
    config.identity.product_code = 2U;
    TEST_ASSERT(canopen_slave_init(&slave, &config) == 0);
    length = 1U;
    TEST_ASSERT(canopen_slave_od_read(
                    &slave, CANOPEN_OD_INDEX_IDENTITY, 0U, &value,
                    &length) == 0);
    TEST_ASSERT((uint8_t)value == 2U);
    config.identity.highest_subindex = 4U;
    config.identity.product_code = 0U;
    config.identity.revision_number = 0U;
    config.identity.serial_number = 0U;
    TEST_ASSERT(canopen_slave_init(&slave, &config) == 0);
    length = 1U;
    TEST_ASSERT(canopen_slave_od_read(
                    &slave, CANOPEN_OD_INDEX_IDENTITY, 0U, &value,
                    &length) == 0);
    TEST_ASSERT((uint8_t)value == 4U);
    for (uint8_t subindex = 2U; subindex <= 4U; subindex++)
    {
        value = UINT32_MAX;
        length = sizeof(value);
        TEST_ASSERT(canopen_slave_od_read(
                        &slave, CANOPEN_OD_INDEX_IDENTITY, subindex, &value,
                        &length) == 0);
        TEST_ASSERT(length == sizeof(value) && LE32_TO_CPU(value) == 0U);
    }
    config.identity.vendor_id = 0U;
    TEST_ASSERT(canopen_slave_init(&slave, &config) == EINVAL);
    config.identity.vendor_id = 1U;
    config.identity.highest_subindex = 0U;
    TEST_ASSERT(canopen_slave_init(&slave, &config) == EINVAL);
    config.identity.highest_subindex = 5U;
    TEST_ASSERT(canopen_slave_init(&slave, &config) == EINVAL);
    return true;
}

/// @brief 验证保留的 TPDO 通信子索引 4 不存在。
static bool test_tpdo_reserved_subindex(void)
{
    uint8_t value = 0U;
    uint32_t length = sizeof(value);

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_od_read(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 4U, &value,
                    &length) == ENOENT);
    TEST_ASSERT(canopen_slave_od_write(
                    &g_slave, CANOPEN_OD_INDEX_TPDO_COMM_BASE, 4U, &value,
                    sizeof(value)) == ENOENT);
    return true;
}

/// @brief 验证保留的 0x1005 第 31 位在初始化时与运行时均被拒绝。
static bool test_sync_reserved_bit(void)
{
    struct canopen_slave slave;
    struct canopen_master master;
    struct canopen_slave_config slave_config = {
        .node_id = 1U,
        .identity = {.highest_subindex = 1U, .vendor_id = 1U},
        .sync_cob_id = 0x80U,
        .time_cob_id = 0x100U,
        .emcy_cob_id = 0x81U,
        .on_send = _test_noop_slave_send};
    struct canopen_master_config master_config = {
        .sync_cob_id = 0x80U,
        .time_cob_id = 0x100U,
        .on_send = _test_master_send};
    uint32_t invalid_sync =
        CPU_TO_LE32(CANOPEN_COB_FLAG_INVALID | CANOPEN_COB_ID_SYNC_DEFAULT);

    TEST_ASSERT(canopen_slave_init(&slave, &slave_config) == 0);
    TEST_ASSERT(canopen_master_init(&master, &master_config) == 0);
    TEST_ASSERT(canopen_slave_od_write(
                    &slave, CANOPEN_OD_INDEX_SYNC_COB_ID, 0U, &invalid_sync,
                    sizeof(invalid_sync)) == EINVAL);
    slave_config.sync_cob_id = CANOPEN_COB_FLAG_INVALID |
                               CANOPEN_COB_ID_SYNC_DEFAULT;
    master_config.sync_cob_id = slave_config.sync_cob_id;
    TEST_ASSERT(canopen_slave_init(&slave, &slave_config) == EINVAL);
    TEST_ASSERT(canopen_master_init(&master, &master_config) == EINVAL);
    return true;
}

/// @brief 穷举 CiA-301 限制的标准 COB-ID 区间。
static bool test_cob_id_restricted_domain(void)
{
    struct canopen_slave slave;
    struct canopen_pdo_config pdo = {
        .mapping = {{.index = 0x2000U,
                     .subindex = 0U,
                     .bit_length = 32U}},
        .mapping_count = 1U};
    struct canopen_slave_config config = {
        .node_id = 1U,
        .identity = {.highest_subindex = 1U, .vendor_id = 1U},
        .sync_cob_id = 0x80U,
        .time_cob_id = 0x100U,
        .emcy_cob_id = 0x81U,
        .tpdos = &pdo,
        .tpdo_count = 1U,
        .on_send = _test_noop_slave_send};

    for (uint32_t identifier = 0U;
         identifier <= CANOPEN_CAN_STD_ID_MASK; identifier++)
    {
        bool restricted =
            identifier <= 0x07FU ||
            (identifier >= 0x101U && identifier <= 0x180U) ||
            (identifier >= 0x581U && identifier <= 0x5FFU) ||
            (identifier >= 0x601U && identifier <= 0x67FU) ||
            (identifier >= 0x6E0U && identifier <= 0x6FFU) ||
            (identifier >= 0x701U && identifier <= 0x7FFU);

        pdo.cob_id = CANOPEN_COB_FLAG_INVALID | identifier;
        TEST_ASSERT((canopen_slave_init(&slave, &config) == 0) ==
                    !restricted);
        pdo.cob_id = CANOPEN_COB_FLAG_INVALID |
                     CANOPEN_COB_FLAG_EXTENDED | identifier;
        TEST_ASSERT(canopen_slave_init(&slave, &config) == 0);
    }
    return true;
}

/// @brief 穷举对外帧封装的字节取值域并验证恢复能力。
static bool test_envelope_exhaustive(void)
{
    struct canopen_frame frame = {0};

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    for (uint16_t dlc = 0U; dlc <= UINT8_MAX; dlc++)
    {
        frame.id = 0x123U;
        frame.ide = 0U;
        frame.rtr = 0U;
        frame.dlc = (uint8_t)dlc;
        TEST_ASSERT((canopen_slave_recv(&g_slave, &frame) == 0) ==
                    (dlc <= CANOPEN_CAN_DATA_SIZE));
        TEST_ASSERT((canopen_master_recv(&g_master, &frame) == 0) ==
                    (dlc <= CANOPEN_CAN_DATA_SIZE));
    }
    frame = (struct canopen_frame){
        .id = CANOPEN_COB_ID_NMT,
        .ide = 0U,
        .rtr = 0U,
        .dlc = 2U,
        .payload.nmt = {.command = CANOPEN_NMT_CMD_PRE_OP, .node_id = 1U}};
    TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_PRE_OP);
    return true;
}

/// @brief 穷举所有 SDO 命令字节，且不残留畸形状态。
static bool test_sdo_command_domain(void)
{
    struct canopen_frame frame = {
        .id = CANOPEN_COB_ID_SDO_RX_BASE + 1U,
        .dlc = CANOPEN_CAN_DATA_SIZE};

    for (uint16_t command = 0U; command <= UINT8_MAX; command++)
    {
        _test_state_reset();
        TEST_ASSERT(_test_pair_init());
        TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
        (void)memset(frame.payload.bytes, 0, sizeof(frame.payload.bytes));
        frame.payload.sdo.command = (uint8_t)command;
        frame.payload.sdo.index_le = CPU_TO_LE16(0x2000U);
        frame.payload.sdo.subindex = 0U;
        TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
    }
    return true;
}

/// @brief 穷举 NMT 命令与心跳状态的字节取值域。
static bool test_nmt_and_heartbeat_domains(void)
{
    struct canopen_frame frame;

    for (uint16_t command = 0U; command <= UINT8_MAX; command++)
    {
        canopen_nmt_state_t expected = CANOPEN_NMT_STATE_PRE_OP;
        _test_state_reset();
        TEST_ASSERT(_test_pair_init());
        TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
        frame = (struct canopen_frame){
            .id = CANOPEN_COB_ID_NMT,
            .dlc = 2U,
            .payload.nmt = {.command = (uint8_t)command, .node_id = 1U}};
        TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
        if (command == CANOPEN_NMT_CMD_START)
        {
            expected = CANOPEN_NMT_STATE_OPERATIONAL;
        }
        else if (command == CANOPEN_NMT_CMD_STOP)
        {
            expected = CANOPEN_NMT_STATE_STOPPED;
        }
        else if (command == CANOPEN_NMT_CMD_RESET_NODE ||
                 command == CANOPEN_NMT_CMD_RESET_COMM)
        {
            expected = CANOPEN_NMT_STATE_INITIALIZING;
        }
        TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) == expected);
    }
    for (uint16_t state = 0U; state <= UINT8_MAX; state++)
    {
        bool valid = state == CANOPEN_NMT_STATE_INITIALIZING ||
                     state == CANOPEN_NMT_STATE_STOPPED ||
                     state == CANOPEN_NMT_STATE_OPERATIONAL ||
                     state == CANOPEN_NMT_STATE_PRE_OP;
        _test_state_reset();
        TEST_ASSERT(_test_pair_init());
        frame = (struct canopen_frame){
            .id = CANOPEN_COB_ID_HEARTBEAT_BASE + 1U,
            .dlc = 1U,
            .payload.heartbeat = {.state = (uint8_t)state}};
        TEST_ASSERT(canopen_master_recv(&g_master, &frame) == 0);
        TEST_ASSERT((g_node_state_count == 1U) == valid);
    }
    return true;
}

/// @brief 穷举带方向的 PDO 传输类型配置域。
static bool test_pdo_transmission_type_domain(void)
{
    struct canopen_slave slave;
    struct canopen_pdo_config pdo = {
        .cob_id = CANOPEN_COB_FLAG_INVALID | 0x181U,
        .mapping = {{.index = 0x2000U,
                     .subindex = 0U,
                     .bit_length = 32U}},
        .mapping_count = 1U};
    struct canopen_slave_config config = {
        .node_id = 1U,
        .identity = {.highest_subindex = 1U, .vendor_id = 1U},
        .sync_cob_id = 0x80U,
        .sync_overflow = 4U,
        .time_cob_id = 0x100U,
        .emcy_cob_id = 0x81U,
        .on_send = _test_noop_slave_send};

    for (uint16_t type = 0U; type <= UINT8_MAX; type++)
    {
        bool tpdo_valid = type <= 240U || type >= 252U;
        bool rpdo_valid = type <= 240U || type >= 254U;
        pdo.transmission_type = (uint8_t)type;
        config.tpdos = &pdo;
        config.tpdo_count = 1U;
        config.rpdos = NULL;
        config.rpdo_count = 0U;
        TEST_ASSERT((canopen_slave_init(&slave, &config) == 0) == tpdo_valid);
        config.tpdos = NULL;
        config.tpdo_count = 0U;
        config.rpdos = &pdo;
        config.rpdo_count = 1U;
        TEST_ASSERT((canopen_slave_init(&slave, &config) == 0) == rpdo_valid);
    }
    return true;
}

/// @brief 运行确定性随机帧，并证明压力之后仍能产生合法流量。
/// @return 所有帧拒绝与压力后恢复检查均通过时返回 true。
#ifndef CANOPEN_SKIP_STRESS
static bool test_stress_random_frames(void)
{
    struct canopen_frame frame;
    uint32_t state = 0x13579BDFUL;
    uint64_t iteration;

    (void)printf("\n    seed=0x%08lX\n", (unsigned long)state);

    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    for (iteration = 0ULL; iteration < 1000000000ULL; iteration++)
    {
        state = state * 1664525UL + 1013904223UL;
        frame.id = state % (CANOPEN_CAN_EXT_ID_MASK + 1UL);
        state = state * 1664525UL + 1013904223UL;
        frame.ide = (uint8_t)(state % 2U);
        state = state * 1664525UL + 1013904223UL;
        frame.rtr = (uint8_t)(state % 2U);
        state = state * 1664525UL + 1013904223UL;
        frame.dlc = (uint8_t)(state % 256U);
        for (uint8_t index = 0U; index < CANOPEN_CAN_DATA_SIZE; index++)
        {
            state = state * 1664525UL + 1013904223UL;
            frame.payload.bytes[index] = (uint8_t)(state % 256U);
        }
        /* 每个随机帧都不得导致崩溃；DLC > 8 必须被拒绝。 */
        TEST_ASSERT((canopen_slave_recv(&g_slave, &frame) == 0) ==
                    (frame.dlc <= CANOPEN_CAN_DATA_SIZE));
        TEST_ASSERT((canopen_master_recv(&g_master, &frame) == 0) ==
                    (frame.dlc <= CANOPEN_CAN_DATA_SIZE));
        /* 周期性注入合法基线：每 1000 帧执行一次 NMT PRE_OP。 */
        if (iteration % 1000ULL == 0ULL)
        {
            frame = (struct canopen_frame){
                .id = CANOPEN_COB_ID_NMT,
                .dlc = 2U,
                .payload.nmt = {.command = CANOPEN_NMT_CMD_PRE_OP,
                                .node_id = 1U}};
            TEST_ASSERT(canopen_slave_recv(&g_slave, &frame) == 0);
            TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                        CANOPEN_NMT_STATE_PRE_OP);
        }
    }
    /* 压力测试之后：重新初始化并验证基本功能完好。 */
    _test_state_reset();
    TEST_ASSERT(_test_pair_init());
    TEST_ASSERT(canopen_slave_poll(&g_slave, 0U) == 0);
    TEST_ASSERT(canopen_slave_nmt_state_get(&g_slave) ==
                CANOPEN_NMT_STATE_PRE_OP);
    return true;
}
#endif /* CANOPEN_SKIP_STRESS */

#if CANOPEN_ENABLE_401
/// @brief 验证 CiA-401 I/O 模块的对象字典操作。
static bool test_401_io(void)
{
    struct canopen_401 io;
    struct canopen_401_config io_cfg = {
        .digital_in_count = 2U, .digital_out_count = 2U,
        .analog_in_count = 2U, .analog_out_count = 2U,
        .analog_resolution = 12U,
        .on_read_di = NULL, .on_write_do = NULL,
        .on_read_ai = NULL, .on_write_ao = NULL};
    canopen_401_init(&io, &io_cfg);

    struct canopen_od_request req;
    (void)memset(&req, 0, sizeof(req));

    /* QUERY 数字输入 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x6000U; req.subindex = 1U;
    TEST_ASSERT(canopen_401_od(&io, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(req.query.info.data_type == CANOPEN_DATA_UNSIGNED8);
    TEST_ASSERT(req.query.info.access == CANOPEN_OD_ACCESS_RO);

    /* QUERY 越界子索引 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x6000U; req.subindex = 3U;
    TEST_ASSERT(canopen_401_od(&io, &req) == CANOPEN_ABORT_SUB_NOT_EXIST);

    /* READ 数字输入（无回调，读取为零） */
    uint8_t di_buf[1] = {0xAA};
    req.operation = CANOPEN_OD_READ; req.index = 0x6000U; req.subindex = 1U;
    req.read.capacity = 1U; req.read.data = di_buf;
    TEST_ASSERT(canopen_401_od(&io, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(di_buf[0] == 0U);

    /* WRITE 数字输出（无回调，无副作用） */
    uint8_t do_val = 0x3CU;
    req.operation = CANOPEN_OD_WRITE; req.index = 0x6200U; req.subindex = 2U;
    req.write.length = 1U; req.write.data = &do_val;
    TEST_ASSERT(canopen_401_od(&io, &req) == CANOPEN_ABORT_NONE);

    /* READ 模拟输入（无回调，读取为零） */
    uint16_t ai_buf16 = 1U;
    req.operation = CANOPEN_OD_READ; req.index = 0x6401U; req.subindex = 1U;
    req.read.capacity = 2U; req.read.data = &ai_buf16;
    TEST_ASSERT(canopen_401_od(&io, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(LE16_TO_CPU(ai_buf16) == 0U);

    /* WRITE 模拟输出（无回调，无副作用） */
    uint16_t ao_val = CPU_TO_LE16(0x5678U);
    req.operation = CANOPEN_OD_WRITE; req.index = 0x6411U; req.subindex = 2U;
    req.write.length = 2U; req.write.data = &ao_val;
    TEST_ASSERT(canopen_401_od(&io, &req) == CANOPEN_ABORT_NONE);

    /* QUERY 无法识别的对象 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x9999U; req.subindex = 0U;
    TEST_ASSERT(canopen_401_od(&io, &req) == CANOPEN_ABORT_NOT_EXIST);

    return true;
}
#endif /* CANOPEN_ENABLE_401 */

#if CANOPEN_ENABLE_406
/// @brief 验证 CiA-406 编码器的对象字典操作。
static bool test_406_encoder(void)
{
    struct canopen_406 enc;
    struct canopen_406_config enc_cfg = {
        .encoder_type = 1U, .resolution = 8192U, .max_revolution = 256U,
        .on_read_position = NULL, .on_set_preset = NULL};
    canopen_406_init(&enc, &enc_cfg);

    struct canopen_od_request req;
    (void)memset(&req, 0, sizeof(req));

    /* QUERY 位置 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x6004U; req.subindex = 0U;
    TEST_ASSERT(canopen_406_od(&enc, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(req.query.info.data_type == CANOPEN_DATA_INTEGER32);
    TEST_ASSERT(req.query.info.access == CANOPEN_OD_ACCESS_RO);

    /* READ 位置（无回调，读取为零） */
    req.operation = CANOPEN_OD_READ; req.index = 0x6004U; req.subindex = 0U;
    int32_t pos_val = 1;
    req.read.capacity = 4U; req.read.data = &pos_val;
    TEST_ASSERT(canopen_406_od(&enc, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(LE32_TO_CPU(pos_val) == 0);

    /* READ 编码器类型 */
    req.operation = CANOPEN_OD_READ; req.index = 0x6501U; req.subindex = 0U;
    uint16_t type_val = 0;
    req.read.capacity = 2U; req.read.data = &type_val;
    TEST_ASSERT(canopen_406_od(&enc, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(LE16_TO_CPU(type_val) == 1U);

    /* WRITE 预设值（无回调，无副作用） */
    int32_t preset = CPU_TO_LE32(100);
    req.operation = CANOPEN_OD_WRITE; req.index = 0x6003U; req.subindex = 0U;
    req.write.length = 4U; req.write.data = &preset;
    TEST_ASSERT(canopen_406_od(&enc, &req) == CANOPEN_ABORT_NONE);

    /* QUERY 无法识别的对象 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x9999U; req.subindex = 0U;
    TEST_ASSERT(canopen_406_od(&enc, &req) == CANOPEN_ABORT_NOT_EXIST);

    return true;
}
#endif /* CANOPEN_ENABLE_406 */

#if CANOPEN_ENABLE_402
/// @brief 验证 CiA-402 伺服 PDS 状态机的迁移。
static bool test_402_servo(void)
{
    struct canopen_402 servo;
    canopen_402_init(&servo, 0x07U); /* PP + PV + HM */

    struct canopen_od_request req;
    (void)memset(&req, 0, sizeof(req));

    /* 初始状态应为 SWITCH_ON_DISABLED */
    TEST_ASSERT(canopen_402_state_get(&servo) == CANOPEN_402_SWITCH_ON_DISABLED);

    /* QUERY 控制字 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x6040U; req.subindex = 0U;
    TEST_ASSERT(canopen_402_od(&servo, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(req.query.info.access == CANOPEN_OD_ACCESS_RW);

    /* QUERY 状态字 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x6041U; req.subindex = 0U;
    TEST_ASSERT(canopen_402_od(&servo, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(req.query.info.access == CANOPEN_OD_ACCESS_RO);

    /* QUERY 运行模式 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x6060U; req.subindex = 0U;
    TEST_ASSERT(canopen_402_od(&servo, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(req.query.info.access == CANOPEN_OD_ACCESS_RW);

    /* QUERY 目标位置 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x607AU; req.subindex = 0U;
    TEST_ASSERT(canopen_402_od(&servo, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(req.query.info.access == CANOPEN_OD_ACCESS_RW);

    /* QUERY 支持的驱动模式 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x6502U; req.subindex = 0U;
    TEST_ASSERT(canopen_402_od(&servo, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(req.query.info.access == CANOPEN_OD_ACCESS_RO);

    /* READ 状态字 */
    req.operation = CANOPEN_OD_READ; req.index = 0x6041U; req.subindex = 0U;
    uint16_t sw = 0;
    req.read.capacity = 2U; req.read.data = &sw;
    TEST_ASSERT(canopen_402_od(&servo, &req) == CANOPEN_ABORT_NONE);

    /* WRITE 轮廓速度 */
    uint32_t pv = CPU_TO_LE32(1000U);
    req.operation = CANOPEN_OD_WRITE; req.index = 0x6081U; req.subindex = 0U;
    req.write.length = 4U; req.write.data = &pv;
    TEST_ASSERT(canopen_402_od(&servo, &req) == CANOPEN_ABORT_NONE);

    /* QUERY 无法识别的对象 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x9999U; req.subindex = 0U;
    TEST_ASSERT(canopen_402_od(&servo, &req) == CANOPEN_ABORT_NOT_EXIST);

    return true;
}
#endif /* CANOPEN_ENABLE_402 */

#if CANOPEN_ENABLE_302
/// @brief 验证 CiA-302-3 OTA 程序控制状态机。
static bool test_302_ota(void)
{
    struct canopen_302 ota;
    struct canopen_302_config ota_cfg = {
        .program_size = 131072U, .software_id = 0x0100U,
        .on_clear = NULL, .on_write = NULL};
    canopen_302_init(&ota, &ota_cfg);

    struct canopen_od_request req;
    (void)memset(&req, 0, sizeof(req));

    /* QUERY 程序控制 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x1F51U; req.subindex = 1U;
    TEST_ASSERT(canopen_302_od(&ota, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(req.query.info.access == CANOPEN_OD_ACCESS_RW);

    /* QUERY 程序数据（DOMAIN） */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x1F50U; req.subindex = 1U;
    TEST_ASSERT(canopen_302_od(&ota, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(req.query.info.object_code == CANOPEN_OBJECT_DOMAIN);

    /* READ 初始状态 = STOPPED */
    req.operation = CANOPEN_OD_READ; req.index = 0x1F51U; req.subindex = 1U;
    uint8_t state = 0xFFU;
    req.read.capacity = 1U; req.read.data = &state;
    TEST_ASSERT(canopen_302_od(&ota, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(state == CANOPEN_302_PROGRAM_STOPPED);

    /* 状态迁移：STOP → CLEAR */
    uint8_t cmd = CANOPEN_302_PROGRAM_CLEARED;
    req.operation = CANOPEN_OD_WRITE; req.index = 0x1F51U; req.subindex = 1U;
    req.write.length = 1U; req.write.data = &cmd;
    TEST_ASSERT(canopen_302_od(&ota, &req) == CANOPEN_ABORT_NONE);

    /* 迁移：CLEARED → FLASHING */
    cmd = CANOPEN_302_PROGRAM_FLASHING;
    req.write.length = 1U; req.write.data = &cmd;
    TEST_ASSERT(canopen_302_od(&ota, &req) == CANOPEN_ABORT_NONE);

    /* 无回调时写入程序数据会失败（符合预期） */
    uint8_t fw_chunk[8] = {0};
    req.operation = CANOPEN_OD_WRITE; req.index = 0x1F50U; req.subindex = 1U;
    req.write.length = 8U; req.write.data = fw_chunk;
    req.write.last = false;
    TEST_ASSERT(canopen_302_od(&ota, &req) == CANOPEN_ABORT_UNSUPPORTED_ACCESS);

    /* QUERY 软件标识 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x1F56U; req.subindex = 1U;
    TEST_ASSERT(canopen_302_od(&ota, &req) == CANOPEN_ABORT_NONE);
    TEST_ASSERT(req.query.info.access == CANOPEN_OD_ACCESS_RO);

    /* QUERY 无法识别的对象 */
    req.operation = CANOPEN_OD_QUERY; req.index = 0x9999U; req.subindex = 0U;
    TEST_ASSERT(canopen_302_od(&ota, &req) == CANOPEN_ABORT_NOT_EXIST);

    return true;
}
#endif /* CANOPEN_ENABLE_302 */

#if CANOPEN_ENABLE_305
static bool g_lss_stored;

static void _test_lss_on_store(void) { g_lss_stored = true; }

/// @brief 验证 CiA-305 LSS 从站协议。
static bool test_305_lss(void)
{
    struct canopen_lss_slave lss;
    struct canopen_frame frame;
    bool ret;

    g_lss_stored = false;
    canopen_lss_slave_init(&lss, 1U, 0x12345678UL, 0x9ABCDEF0UL,
                           0x11111111UL, 0x22222222UL, _test_lss_on_store);

    /* 1. 默认不处于 LSS 模式 */
    TEST_ASSERT(!canopen_lss_slave_identify_get(&lss));
    TEST_ASSERT(!canopen_lss_slave_send(&lss, &frame));

    /* 2. Switch Mode Global —— 进入 LSS 模式 */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_SWITCH_MODE_GLOBAL;
    frame.payload.bytes[1] = 1U; /* 进入 */
    ret = canopen_lss_slave_recv(&lss, &frame);
    TEST_ASSERT(ret);

    /* 3. Switch Mode Selective —— 按顺序匹配全部 4 个字段 */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_VENDOR;
    frame.payload.bytes[1] = 0x78U; frame.payload.bytes[2] = 0x56U;
    frame.payload.bytes[3] = 0x34U; frame.payload.bytes[4] = 0x12U;
    TEST_ASSERT(canopen_lss_slave_recv(&lss, &frame));

    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX; frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_PRODUCT;
    frame.payload.bytes[1] = 0xF0U; frame.payload.bytes[2] = 0xDEU;
    frame.payload.bytes[3] = 0xBCU; frame.payload.bytes[4] = 0x9AU;
    TEST_ASSERT(canopen_lss_slave_recv(&lss, &frame));

    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX; frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_REVISION;
    frame.payload.bytes[1] = 0x11U; frame.payload.bytes[2] = 0x11U;
    frame.payload.bytes[3] = 0x11U; frame.payload.bytes[4] = 0x11U;
    TEST_ASSERT(canopen_lss_slave_recv(&lss, &frame));

    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX; frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_SERIAL;
    frame.payload.bytes[1] = 0x22U; frame.payload.bytes[2] = 0x22U;
    frame.payload.bytes[3] = 0x22U; frame.payload.bytes[4] = 0x22U;
    ret = canopen_lss_slave_recv(&lss, &frame);
    TEST_ASSERT(ret);

    /* 4. Configure Node ID —— 设为 5 */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_CONFIGURE_NODE_ID;
    frame.payload.bytes[1] = 5U;
    ret = canopen_lss_slave_recv(&lss, &frame);
    TEST_ASSERT(ret);

    /* 5. Configure Bit Timing —— 设为索引 2 */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_CONFIGURE_BIT_TIMING;
    frame.payload.bytes[2] = 2U;
    ret = canopen_lss_slave_recv(&lss, &frame);
    TEST_ASSERT(ret);

    /* 6. Activate Bit Timing —— 延迟 2 ms，由 elapsed_us 驱动。 */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_ACTIVATE_BIT_TIMING;
    frame.payload.bytes[1] = 2U; /* delay = 2 ms，小端序 */
    ret = canopen_lss_slave_recv(&lss, &frame);
    TEST_ASSERT(ret);
    TEST_ASSERT(lss.pending_baud);
    canopen_lss_slave_poll(&lss, 0U);
    TEST_ASSERT(lss.pending_baud);
    canopen_lss_slave_poll(&lss, 1999U);
    TEST_ASSERT(lss.pending_baud);
    canopen_lss_slave_poll(&lss, 1U);
    TEST_ASSERT(!lss.pending_baud);
    TEST_ASSERT(lss.baud_state == CANOPEN_LSS_BAUD_FAILED);
    TEST_ASSERT(lss.baud_result == -ENOSYS);

    /* 7. Store Configuration */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_STORE_CONFIGURATION;
    ret = canopen_lss_slave_recv(&lss, &frame);
    TEST_ASSERT(ret);
    TEST_ASSERT(g_lss_stored);

    /* 8. Inquire Node ID —— 应产生响应 */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_INQUIRE_NODE_ID;
    (void)canopen_lss_slave_recv(&lss, &frame);
    /* 检查是否有响应帧处于挂起状态 */
    TEST_ASSERT(canopen_lss_slave_send(&lss, &frame));
    TEST_ASSERT(frame.id == CANOPEN_LSS_COB_ID_TX);
    TEST_ASSERT(frame.dlc == 8U);

    /* 9. Identify Remote Slave —— 启动 */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_IDENTIFY_REMOTE_SLAVE;
    (void)canopen_lss_slave_recv(&lss, &frame);
    TEST_ASSERT(canopen_lss_slave_identify_get(&lss));

    /* 10. Identify Remote Slave —— 停止 */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_IDENTIFY_REMOTE_SLAVE_STOP;
    (void)canopen_lss_slave_recv(&lss, &frame);
    TEST_ASSERT(!canopen_lss_slave_identify_get(&lss));

    /* 11. Switch Mode Global —— 退出 LSS 模式 */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = CANOPEN_LSS_COB_ID_RX;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_SWITCH_MODE_GLOBAL;
    frame.payload.bytes[1] = 0U; /* 退出 */
    ret = canopen_lss_slave_recv(&lss, &frame);
    TEST_ASSERT(ret);

    /* 12. 忽略非 LSS 的 COB-ID */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = 0x123U;
    frame.dlc = 8U;
    frame.payload.bytes[0] = CANOPEN_LSS_CMD_SWITCH_MODE_GLOBAL;
    ret = canopen_lss_slave_recv(&lss, &frame);
    TEST_ASSERT(!ret);

    return true;
}
#endif /* CANOPEN_ENABLE_305 */

#if CANOPEN_ENABLE_304
/// @brief 验证 CiA-304 安全通信的基本操作。
static bool test_304_safety(void)
{
    struct canopen_safety safety;
    struct canopen_safety_config cfg = {
        .srdo_tx_cob_id_1 = 0x101U,
        .srdo_tx_cob_id_2 = 0x102U,
        .srdo_rx_cob_id_1 = 0x103U,
        .srdo_rx_cob_id_2 = 0x104U,
        .tx_data_len = 4U,
        .rx_data_len = 4U,
        .rx_timeout_ms = 100U,
        .on_safe_state = NULL,
        .on_srdo_recv  = NULL,
    };

    canopen_safety_init(&safety, &cfg);

    /* 1. 初始状态 —— 安全（启动时默认 STO 激活） */
    TEST_ASSERT(canopen_safety_state_get(&safety));

    /* 2. 解除 STO */
    canopen_safety_sto_deactivate(&safety);
    TEST_ASSERT(!canopen_safety_state_get(&safety));

    /* 3. 激活 STO */
    canopen_safety_sto_activate(&safety);
    TEST_ASSERT(canopen_safety_state_get(&safety));

    /* 4. 设置 TX 数据 */
    uint8_t test_data[4] = {0xAA, 0xBB, 0xCC, 0xDD};
    canopen_safety_data_set(&safety, test_data, 4U);

    /* 5. 接收一帧 SRDO 并验证其被消费 */
    struct canopen_frame frame;
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = cfg.srdo_rx_cob_id_1;
    frame.dlc = 8U;
    frame.payload.bytes[0] = 0x11U; frame.payload.bytes[1] = 0x22U;
    frame.payload.bytes[2] = 0x33U; frame.payload.bytes[3] = 0x44U;
    bool consumed = _canopen_safety_recv(&safety, &frame);
    TEST_ASSERT(consumed);

    /* 6. Poll 推进定时器 */
    canopen_safety_poll(&safety, 50000U);

    /* 7. 忽略非 SRDO 的 COB-ID */
    (void)memset(&frame, 0, sizeof(frame));
    frame.id  = 0x123U;
    frame.dlc = 8U;
    consumed = _canopen_safety_recv(&safety, &frame);
    TEST_ASSERT(!consumed);

    return true;
}
#endif /* CANOPEN_ENABLE_304 */

int main(void)
{
    static const struct
    {
        const char *name;
        bool (*run)(void);
    } tests[] = {
        {"lifecycle_nmt", test_lifecycle_nmt},
        {"bootup_nmt_reentry", test_bootup_nmt_reentry},
        {"sync_nmt_reentry", test_sync_nmt_reentry},
        {"preop_service_gating", test_preop_service_gating},
        {"object_dictionary", test_object_dictionary},
        {"storage_objects", test_storage_objects},
        {"core_od_layout", test_core_od_layout},
        {"communication_profile_runtime", test_communication_profile_runtime},
        {"error_behavior_object", test_error_behavior_object},
        {"cob_id_write_sequence", test_cob_id_write_sequence},
#if CANOPEN_SLAVE_SDO_SERVER_MAX > 1U
        {"sdo_parameter_rules", test_sdo_parameter_rules},
#endif
        {"pdo_dynamic_mapping", test_pdo_dynamic_mapping},
        {"sdo_expedited", test_sdo_expedited},
        {"sdo_segmented", test_sdo_segmented},
        {"sdo_block", test_sdo_block},
        {"sdo_block_protocol_switch", test_sdo_block_protocol_switch},
        {"sdo_zero_length", test_sdo_zero_length},
        {"sdo_block_retransmission", test_sdo_block_retransmission},
        {"pdo_sync", test_pdo_sync},
        {"tpdo_sync_rtr", test_tpdo_sync_rtr},
        {"auxiliary_services", test_auxiliary_services},
        {"heartbeat_bootup_monitoring", test_heartbeat_bootup_monitoring},
        {"nmt_service_termination", test_nmt_service_termination},
        {"emcy_deferred", test_emcy_deferred},
        {"pdo_sync_error_reporting", test_pdo_sync_error_reporting},
        {"external_protocol_boundaries", test_external_protocol_boundaries},
        {"timer_and_guarding_boundaries", test_timer_and_guarding_boundaries},
        {"sdo_timeout", test_sdo_timeout},
        {"sdo_server_timeout", test_sdo_server_timeout},
        {"sdo_abort_identity", test_sdo_abort_identity},
        {"poll_precision", test_poll_precision},
        {"sync_timing", test_sync_timing},
#if CANOPEN_ENABLE_304 || CANOPEN_ENABLE_305
        {"profile_integration", test_profile_integration},
#endif
        {"configuration_and_isolation", test_configuration_and_isolation},
        {"identity_object", test_identity_object},
        {"tpdo_reserved_subindex", test_tpdo_reserved_subindex},
        {"sync_reserved_bit", test_sync_reserved_bit},
        {"cob_id_restricted_domain", test_cob_id_restricted_domain},
        {"envelope_exhaustive", test_envelope_exhaustive},
        {"sdo_command_domain", test_sdo_command_domain},
        {"nmt_and_heartbeat_domains", test_nmt_and_heartbeat_domains},
        {"pdo_transmission_type_domain", test_pdo_transmission_type_domain},
#ifndef CANOPEN_SKIP_STRESS
        {"stress_random_frames", test_stress_random_frames},
#endif
#if CANOPEN_ENABLE_401
        {"401_io", test_401_io},
#endif
#if CANOPEN_ENABLE_406
        {"406_encoder", test_406_encoder},
#endif
#if CANOPEN_ENABLE_402
        {"402_servo", test_402_servo},
#endif
#if CANOPEN_ENABLE_302
        {"302_ota", test_302_ota},
#endif
#if CANOPEN_ENABLE_305
        {"305_lss", test_305_lss},
        {"lss_timing", test_lss_timing},
#endif
#if CANOPEN_ENABLE_304
        {"304_safety", test_304_safety},
        {"safety_timing", test_safety_timing},
#endif
    };

    for (size_t index = 0U; index < sizeof(tests) / sizeof(tests[0]); index++)
    {
        if (!tests[index].run())
        {
            (void)printf("FAILED: %s\n", tests[index].name);
            return 1;
        }
        (void)printf("PASS: %s\n", tests[index].name);
    }
    (void)printf("ALL TESTS PASSED\n");
    return 0;
}
