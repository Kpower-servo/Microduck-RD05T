/// @file test_sync_timing.c
/// @brief 通过公开的管理器与从站 API 进行 SYNC 时序回归测试。
#include "../canopen.h"
#include <stdio.h>

#define SYNC_CHECK(condition) \
    do { if (!(condition)) { \
        (void)printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        return false; } } while (0)

static uint32_t _master_syncs;
static uint32_t _slave_syncs;
static uint32_t _received_pdos;
static canopen_master_t _loop_master;
static canopen_slave_t _loop_slave;
static bool _loop_reply;
static uint8_t _loop_reply_value;
static uint32_t _loop_errors;
static uint32_t _slave_received_pdos;
static uint8_t _slave_received_value;

/// @brief 统计管理器发出的 SYNC 帧。
/// @param self [in,out] 由夹具持有的测试管理器。
/// @param frame [in] 仅在该回调期间借用的帧。
static void _sync_master_send(canopen_master_t self,
                               const struct canopen_frame *frame)
{
    (void)self;
    if (frame->id == 0x80U)
    {
        _master_syncs++;
    }
    if (_loop_slave != NULL && frame->id == 0x201U)
    {
        if (canopen_slave_recv(_loop_slave, frame) != 0)
        {
            _loop_errors++;
        }
    }
}

/// @brief 统计从站发出的 SYNC 帧。
/// @param self [in,out] 由夹具持有的测试从站。
/// @param frame [in] 仅在该回调期间借用的帧。
static void _sync_slave_send(canopen_slave_t self,
                              const struct canopen_frame *frame)
{
    (void)self;
    if (frame->id == 0x80U)
    {
        _slave_syncs++;
        if (_loop_master != NULL && canopen_master_recv(_loop_master, frame) != 0)
        {
            _loop_errors++;
        }
    }
    if (_loop_master != NULL && frame->id == 0x81U)
    {
        _loop_errors++;
    }
}

/// @brief 统计应用可见的 PDO 接收次数。
/// @param self [in,out] 由夹具持有的测试管理器。
/// @param message [in,out] 借用的同步 PDO 报文。
/// @return 观测到该报文后返回零。
static error_t _sync_pdo(canopen_master_t self,
                          struct canopen_pdo_message *message)
{
    (void)self;
    if (message->direction == CANOPEN_PDO_CONSUME)
    {
        _received_pdos++;
    }
    else
    {
        message->produce.data[0] = _loop_reply_value;
        message->produce.length = 1U;
    }
    return 0;
}

/// @brief 以下一份 RPDO 采样同步应答从站产生的 SYNC。
/// @param self [in,out] 接收该 SYNC 的测试管理器。
/// @param counter [in] 当前 SYNC 计数器，在该零计数器测试中未被使用。
static void _sync_master_reply(canopen_master_t self, uint8_t counter)
{
    (void)counter;
    if (_loop_reply && canopen_master_rpdo_request(self, 1U) != 0)
    {
        _loop_errors++;
    }
}

/// @brief 观测从站在后续每次 SYNC 处提交的采样。
/// @param self [in,out] 在该回调期间借用的测试从站。
/// @param message [in,out] 一份应用可见的 PDO 采样。
/// @return 记录已提交采样后返回零。
static error_t _sync_slave_pdo(canopen_slave_t self,
                               struct canopen_pdo_message *message)
{
    (void)self;
    if (message->direction == CANOPEN_PDO_CONSUME && message->consume.length == 1U)
    {
        _slave_received_pdos++;
        _slave_received_value = message->consume.data[0];
    }
    return 0;
}

/// @brief 验证两个生产者的实际发送窗口与周期相位。
/// @return 零值、精确、超大与全宽步长的处理均正确时返回 true。
bool test_sync_timing(void)
{
    static const uint32_t periods[] = {1U, 100U, 10000U, UINT32_MAX};
    static const struct canopen_pdo_config tpdo = {
        .cob_id = 0x181U, .transmission_type = 1U};
    static const struct canopen_pdo_config rpdo = {
        .cob_id = 0x201U, .transmission_type = 1U};
    struct canopen_master master;
    struct canopen_slave slave;
    struct canopen_master_config master_config = {
        .sync_cob_id = CANOPEN_SYNC_FLAG_PRODUCER | 0x80U,
        .sync_cycle_us = 10000U, .sync_window_us = 5000U,
        .time_cob_id = 0x100U,
        .tpdos = &tpdo, .tpdo_count = 1U,
        .on_send = _sync_master_send, .on_pdo = _sync_pdo};
    struct canopen_slave_config slave_config = {
        .node_id = 1U, .identity = {.highest_subindex = 1U, .vendor_id = 1U},
        .sync_cob_id = CANOPEN_SYNC_FLAG_PRODUCER | 0x80U,
        .sync_cycle_us = 10000U, .sync_window_us = 5000U,
        .time_cob_id = 0x100U, .emcy_cob_id = 0x81U,
        .on_send = _sync_slave_send};
    const struct canopen_frame start = {
        .id = 0U, .dlc = 2U,
        .payload.nmt = {.command = CANOPEN_NMT_CMD_START, .node_id = 1U}};
    const struct canopen_frame frame = {
        .id = 0x181U, .dlc = 1U, .payload.bytes = {0x5AU}};

    _master_syncs = 0U;
    _slave_syncs = 0U;
    _received_pdos = 0U;
    _loop_master = NULL;
    _loop_slave = NULL;
    SYNC_CHECK(canopen_master_init(&master, &master_config) == 0);
    SYNC_CHECK(canopen_slave_init(&slave, &slave_config) == 0);
    SYNC_CHECK(canopen_slave_poll(&slave, 0U) == 0);
    SYNC_CHECK(canopen_slave_recv(&slave, &start) == 0);
    SYNC_CHECK(canopen_master_poll(&master, 10000U) == 0);
    SYNC_CHECK(canopen_slave_poll(&slave, 10000U) == 0);
    SYNC_CHECK(_master_syncs == 1U && _slave_syncs == 1U);
    SYNC_CHECK(master.sync_window_open && slave.sync_window_open);
    SYNC_CHECK(master.sync_window_elapsed_us == 0U &&
               slave.sync_window_elapsed_us == 0U);
    SYNC_CHECK(canopen_master_recv(&master, &frame) == 0);
    SYNC_CHECK(_received_pdos == 1U);
    for (uint32_t i = 0U; i < 100U; i++)
    {
        SYNC_CHECK(canopen_master_poll(&master, 0U) == 0);
        SYNC_CHECK(canopen_slave_poll(&slave, 0U) == 0);
    }
    SYNC_CHECK(_master_syncs == 1U && _slave_syncs == 1U);
    SYNC_CHECK(master.sync_window_elapsed_us == 0U &&
               slave.sync_window_elapsed_us == 0U);
    SYNC_CHECK(canopen_master_poll(&master, 4999U) == 0);
    SYNC_CHECK(canopen_slave_poll(&slave, 4999U) == 0);
    SYNC_CHECK(master.sync_window_open && slave.sync_window_open);
    SYNC_CHECK(canopen_master_recv(&master, &frame) == 0);
    SYNC_CHECK(_received_pdos == 2U);
    SYNC_CHECK(canopen_master_poll(&master, 1U) == 0);
    SYNC_CHECK(canopen_slave_poll(&slave, 1U) == 0);
    SYNC_CHECK(!master.sync_window_open && !slave.sync_window_open);
    SYNC_CHECK(canopen_master_recv(&master, &frame) == 0);
    SYNC_CHECK(_received_pdos == 2U);

    /* 错过多个周期时现在只发出一帧，并开启一个完整的新窗口。 */
    SYNC_CHECK(canopen_master_poll(&master, 31000U) == 0);
    SYNC_CHECK(canopen_slave_poll(&slave, 31000U) == 0);
    SYNC_CHECK(_master_syncs == 2U && _slave_syncs == 2U);
    SYNC_CHECK(master.sync_elapsed_us == 6000U && slave.sync_elapsed_us == 6000U);
    SYNC_CHECK(master.sync_window_open && slave.sync_window_open);
    SYNC_CHECK(master.sync_window_elapsed_us == 0U &&
               slave.sync_window_elapsed_us == 0U);

    /* 独立的 64 位基准实现用于校验 32 位实现，其中包括
       非零相位加上 UINT32_MAX 的情形，且不直接改动定时器状态。 */
    for (size_t p = 0U; p < sizeof(periods) / sizeof(periods[0]); p++)
    {
        uint64_t phase = 0U;
        uint32_t state = 0xB28C741DU;
        master_config.sync_cycle_us = periods[p];
        slave_config.sync_cycle_us = periods[p];
        master_config.sync_window_us = 1U;
        slave_config.sync_window_us = 1U;
        SYNC_CHECK(canopen_master_init(&master, &master_config) == 0);
        SYNC_CHECK(canopen_slave_init(&slave, &slave_config) == 0);
        SYNC_CHECK(canopen_slave_poll(&slave, 0U) == 0);
        SYNC_CHECK(canopen_slave_recv(&slave, &start) == 0);
        for (uint32_t i = 0U; i < 10000U; i++)
        {
            uint32_t before_master = _master_syncs;
            uint32_t before_slave = _slave_syncs;
            uint32_t elapsed;
            bool due;
            state = state * 1664525U + 1013904223U;
            elapsed = i % 4U == 0U ? 0U :
                      (i % 4U == 1U ? UINT32_MAX : state);
            phase += elapsed;
            due = phase >= periods[p];
            phase %= periods[p];
            SYNC_CHECK(canopen_master_poll(&master, elapsed) == 0);
            SYNC_CHECK(canopen_slave_poll(&slave, elapsed) == 0);
            SYNC_CHECK(master.sync_elapsed_us == phase && slave.sync_elapsed_us == phase);
            SYNC_CHECK(_master_syncs - before_master == (uint32_t)due);
            SYNC_CHECK(_slave_syncs - before_slave == (uint32_t)due);
            if (due)
            {
                SYNC_CHECK(master.sync_window_open && slave.sync_window_open);
                SYNC_CHECK(master.sync_window_elapsed_us == 0U &&
                           slave.sync_window_elapsed_us == 0U);
            }
        }
    }

    /* 同步对端可以在 SYNC 发送钩子返回之前作出应答。
       现在就接收该 RPDO，但仅在下一次 SYNC 处提交它。 */
    master_config.sync_cob_id = 0x80U;
    master_config.sync_cycle_us = 0U;
    master_config.sync_window_us = 5000U;
    master_config.rpdos = &rpdo;
    master_config.rpdo_count = 1U;
    master_config.on_sync = _sync_master_reply;
    slave_config.sync_cycle_us = 10000U;
    slave_config.sync_window_us = 5000U;
    slave_config.rpdos = &rpdo;
    slave_config.rpdo_count = 1U;
    slave_config.on_pdo = _sync_slave_pdo;
    SYNC_CHECK(canopen_master_init(&master, &master_config) == 0);
    SYNC_CHECK(canopen_slave_init(&slave, &slave_config) == 0);
    SYNC_CHECK(canopen_slave_poll(&slave, 0U) == 0);
    SYNC_CHECK(canopen_slave_recv(&slave, &start) == 0);
    _loop_master = &master;
    _loop_slave = &slave;
    _loop_reply = true;
    _loop_reply_value = 0x31U;
    _loop_errors = 0U;
    _slave_received_pdos = 0U;
    _slave_received_value = 0U;
    SYNC_CHECK(canopen_slave_poll(&slave, 10000U) == 0);
    SYNC_CHECK(_loop_errors == 0U && slave.rpdos[0].received_pending);
    SYNC_CHECK(_slave_received_pdos == 0U && slave.sync_window_open);
    SYNC_CHECK(canopen_slave_poll(&slave, 5000U) == 0);
    SYNC_CHECK(!slave.sync_window_open && _slave_received_pdos == 0U);
    _loop_reply_value = 0x72U;
    SYNC_CHECK(canopen_slave_poll(&slave, 5000U) == 0);
    SYNC_CHECK(_loop_errors == 0U && _slave_received_pdos == 1U);
    SYNC_CHECK(_slave_received_value == 0x31U && slave.rpdos[0].received_pending);
    SYNC_CHECK(canopen_slave_poll(&slave, 0U) == 0 && _slave_received_pdos == 1U);
    _loop_reply = false;
    SYNC_CHECK(canopen_slave_sync_send(&slave) == 0);
    SYNC_CHECK(_loop_errors == 0U && _slave_received_pdos == 2U);
    SYNC_CHECK(_slave_received_value == 0x72U && !slave.rpdos[0].received_pending);
    _loop_master = NULL;
    _loop_slave = NULL;
    return true;
}
