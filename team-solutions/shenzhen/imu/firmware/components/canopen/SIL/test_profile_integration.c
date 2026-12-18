/// @file test_profile_integration.c
/// @brief 通过 CANopen 从站核心验证可选剖面的时序。
#include "../canopen.h"

#if CANOPEN_ENABLE_304 || CANOPEN_ENABLE_305

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#if CANOPEN_ENABLE_304
#include "../canopen_slave_304.h"
#endif
#if CANOPEN_ENABLE_305
#include "../canopen_slave_305.h"
#endif

#define PROFILE_CHECK(condition)                                               \
    do                                                                        \
    {                                                                         \
        if (!(condition))                                                     \
        {                                                                     \
            (void)printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
            return false;                                                     \
        }                                                                     \
    } while (0)

struct profile_fixture
{
    struct canopen_slave slave;
    struct canopen_frame frames[64];
    uint32_t frame_count;
    bool frame_overflow;
#if CANOPEN_ENABLE_305
    uint32_t baud_calls;
    uint8_t applied_index;
    bool baud_callback_state_valid;
#endif
};

/// @brief 在同步回调返回之前拷贝从站的实际输出。
/// @param self [in,out] 作为夹具第一个成员保存的从站。
/// @param frame [in] 借用的物理 CAN 帧，保留在夹具日志中。
static void _profile_send(canopen_slave_t self,
                          const struct canopen_frame *frame)
{
    struct profile_fixture *fixture = (struct profile_fixture *)self;
    if (fixture->frame_count >= sizeof(fixture->frames) / sizeof(fixture->frames[0]))
    {
        fixture->frame_overflow = true;
        return;
    }
    fixture->frames[fixture->frame_count] = *frame;
    fixture->frame_count++;
}

/// @brief 启动一个真实从站，并使其周期性产生心跳与 SYNC。
/// @param fixture [out] 为本测试初始化的独立夹具。
/// @param period_us [in] 心跳与 SYNC 周期，需能被 1000 微秒整除。
/// @return 初始化与首个启动报文均成功时返回 true。
static bool _profile_setup(struct profile_fixture *fixture, uint32_t period_us)
{
    const struct canopen_slave_config config = {
        .node_id = 1U,
        .identity = {.highest_subindex = 4U, .vendor_id = 1U,
                     .product_code = 2U, .revision_number = 3U, .serial_number = 4U},
        .sync_cob_id = CANOPEN_SYNC_FLAG_PRODUCER | 0x80U,
        .sync_cycle_us = period_us,
        .time_cob_id = CANOPEN_COB_FLAG_INVALID | 0x100U,
        .emcy_cob_id = 0x81U,
        .heartbeat_producer_ms = (uint16_t)(period_us / 1000U),
        .on_send = _profile_send
    };
    (void)memset(fixture, 0, sizeof(*fixture));
    PROFILE_CHECK(canopen_slave_init(&fixture->slave, &config) == 0);
    PROFILE_CHECK(canopen_slave_poll(&fixture->slave, 0U) == 0);
    PROFILE_CHECK(fixture->frame_count == 1U);
    PROFILE_CHECK(fixture->frames[0].id == 0x701U && fixture->frames[0].dlc == 1U &&
                  fixture->frames[0].payload.bytes[0] == 0U);
    fixture->frame_count = 0U;
    return true;
}

/// @brief 统计捕获输出中属于某个 COB-ID 的物理帧。
/// @param fixture [in] 仅包含已初始化帧日志项的夹具。
/// @param id [in] 期望的物理 CAN 标识符。
/// @return 匹配的帧数量。
static uint32_t _profile_count(const struct profile_fixture *fixture, uint32_t id)
{
    uint32_t count = 0U;
    for (uint32_t index = 0U; index < fixture->frame_count; index++)
    {
        if (fixture->frames[index].id == id)
        {
            count++;
        }
    }
    return count;
}

#if CANOPEN_ENABLE_304
/// @brief 为已启动的从站挂接一个独立初始化的安全数据生产者。
/// @param fixture [in,out] 其内嵌安全状态已被初始化的从站夹具。
static void _profile_safety_attach(struct profile_fixture *fixture)
{
    const struct canopen_safety_config config = {
        .srdo_tx_cob_id_1 = 0x101U, .srdo_tx_cob_id_2 = 0x102U,
        .srdo_rx_cob_id_1 = 0x103U, .srdo_rx_cob_id_2 = 0x104U,
        .tx_data_len = 5U, .rx_data_len = 0U, .rx_timeout_ms = 0U,
        .on_safe_state = NULL, .on_srdo_recv = NULL
    };
    const uint8_t data[5] = {0x11U, 0x22U, 0x33U, 0x44U, 0x55U};
    canopen_safety_init(&fixture->slave.safety, &config);
    canopen_safety_data_set(&fixture->slave.safety, data, sizeof(data));
}

/// @brief 验证到期的安全帧对不会破坏普通心跳与 SYNC 帧。
/// @return 全部四个独立的物理帧都到达 on_send 时返回 true。
static bool _profile_safety_integration(void)
{
    const uint8_t first[8] = {1U, 0x11U, 0x22U, 0x33U, 0x44U, 0x55U, 0x20U, 0x66U};
    const uint8_t second[8] = {1U, 0x11U, 0x22U, 0x33U, 0x44U, 0x55U, 0xDFU, 0x99U};
    struct profile_fixture fixture;

    PROFILE_CHECK(_profile_setup(&fixture, 10000U));
    _profile_safety_attach(&fixture);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 0U) == 0);
    PROFILE_CHECK(fixture.frame_count == 0U);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 9999U) == 0);
    PROFILE_CHECK(fixture.frame_count == 0U);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 1U) == 0);
    PROFILE_CHECK(fixture.frame_count == 4U && !fixture.frame_overflow);
    PROFILE_CHECK(_profile_count(&fixture, 0x701U) == 1U);
    PROFILE_CHECK(_profile_count(&fixture, 0x80U) == 1U);
    PROFILE_CHECK(_profile_count(&fixture, 0x101U) == 1U);
    PROFILE_CHECK(_profile_count(&fixture, 0x102U) == 1U);
    for (uint32_t index = 0U; index < fixture.frame_count; index++)
    {
        const struct canopen_frame *frame = &fixture.frames[index];
        PROFILE_CHECK(frame->ide == 0U && frame->rtr == 0U);
        switch (frame->id)
        {
        case 0x701U:
            PROFILE_CHECK(frame->dlc == 1U && frame->payload.bytes[0] == 127U);
            break;
        case 0x80U:
            PROFILE_CHECK(frame->dlc == 0U);
            break;
        case 0x101U:
            PROFILE_CHECK(frame->dlc == 8U && memcmp(frame->payload.bytes, first, 8U) == 0);
            break;
        case 0x102U:
            PROFILE_CHECK(frame->dlc == 8U && memcmp(frame->payload.bytes, second, 8U) == 0);
            break;
        default:
            PROFILE_CHECK(false);
        }
    }
    PROFILE_CHECK(!fixture.slave.safety.tx_pending_1 && !fixture.slave.safety.tx_pending_2);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 0U) == 0);
    PROFILE_CHECK(fixture.frame_count == 4U);
    return true;
}
#endif

#if CANOPEN_ENABLE_305
/// @brief 记录内嵌 LSS 状态所请求的硬件切换。
/// @param self [in,out] 由调用方拥有的从站夹具中的 LSS 成员。
/// @param table_index [in] 请求的标准波特率表索引。
/// @return 返回 0 以模拟一次成功的硬件切换。
static error_t _profile_apply_baud(struct canopen_lss_slave *self, uint8_t table_index)
{
    struct canopen_slave *slave = (struct canopen_slave *)(
        (unsigned char *)self - offsetof(struct canopen_slave, lss));
    struct profile_fixture *fixture = (struct profile_fixture *)slave;
    fixture->baud_calls++;
    fixture->applied_index = table_index;
    fixture->baud_callback_state_valid = self->pending_baud &&
        self->baud_state == CANOPEN_LSS_BAUD_SETTLE;
    return 0;
}

/// @brief 验证物理 LSS 应答、静默激活区间与恢复过程。
/// @return 主栈驱动了两段延时并恢复正常 TX 时返回 true。
static bool _profile_lss_integration(void)
{
    const struct canopen_lss_slave_config lss_config = {
        .node_id = 1U, .vendor_id = 1U, .product_code = 2U,
        .revision_number = 3U, .serial_number = 4U, .on_store = NULL,
        .on_set_baudrate = _profile_apply_baud
    };
    const struct canopen_frame global = {
        .id = 0x7E5U, .ide = 0U, .rtr = 0U, .dlc = 8U,
        .payload.bytes = {0x04U, 1U, 0U, 0U, 0U, 0U, 0U, 0U}
    };
    const struct canopen_frame configure = {
        .id = 0x7E5U, .ide = 0U, .rtr = 0U, .dlc = 8U,
        .payload.bytes = {0x13U, 0U, 2U, 0U, 0U, 0U, 0U, 0U}
    };
    const struct canopen_frame activate = {
        .id = 0x7E5U, .ide = 0U, .rtr = 0U, .dlc = 8U,
        .payload.bytes = {0x15U, 10U, 0U, 0U, 0U, 0U, 0U, 0U}
    };
    const uint8_t response[8] = {0x13U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    const struct canopen_frame nmt_stop = {
        .id = 0U, .ide = 0U, .rtr = 0U, .dlc = 2U, .payload.bytes = {2U, 1U}
    };
    struct profile_fixture fixture;

    PROFILE_CHECK(_profile_setup(&fixture, 1000U));
    PROFILE_CHECK(canopen_lss_slave_init_config(&fixture.slave.lss, &lss_config) == 0);
#if CANOPEN_ENABLE_304
    _profile_safety_attach(&fixture);
#endif
    PROFILE_CHECK(canopen_slave_recv(&fixture.slave, &global) == 0);
    PROFILE_CHECK(fixture.frame_count == 0U);
    PROFILE_CHECK(canopen_slave_recv(&fixture.slave, &configure) == 0);
    PROFILE_CHECK(fixture.frame_count == 1U);
    PROFILE_CHECK(fixture.frames[0].id == 0x7E4U && fixture.frames[0].dlc == 8U);
    PROFILE_CHECK(memcmp(fixture.frames[0].payload.bytes, response, 8U) == 0);
    PROFILE_CHECK(canopen_slave_recv(&fixture.slave, &activate) == 0);
    PROFILE_CHECK(fixture.slave.lss.pending_baud && fixture.frame_count == 1U);
    PROFILE_CHECK(canopen_slave_sync_send(&fixture.slave) != 0);
    PROFILE_CHECK(canopen_slave_recv(&fixture.slave, &nmt_stop) == 0);
    PROFILE_CHECK(fixture.slave.nmt_state == CANOPEN_NMT_STATE_PRE_OP);
    PROFILE_CHECK(canopen_slave_recv(&fixture.slave, &configure) == 0);
    PROFILE_CHECK(fixture.frame_count == 1U);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 0U) == 0);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 9999U) == 0);
    PROFILE_CHECK(fixture.baud_calls == 0U && fixture.frame_count == 1U);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 1U) == 0);
    PROFILE_CHECK(fixture.baud_calls == 1U && fixture.applied_index == 2U);
    PROFILE_CHECK(fixture.baud_callback_state_valid && fixture.slave.lss.pending_baud);
    PROFILE_CHECK(fixture.frame_count == 1U);
    PROFILE_CHECK(canopen_slave_sync_send(&fixture.slave) != 0);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 0U) == 0);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 9999U) == 0);
    PROFILE_CHECK(fixture.slave.lss.pending_baud && fixture.frame_count == 1U);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 1U) == 0);
    PROFILE_CHECK(!fixture.slave.lss.pending_baud && fixture.baud_calls == 1U);
    PROFILE_CHECK(fixture.slave.lss.baud_state == CANOPEN_LSS_BAUD_COMPLETE);
    PROFILE_CHECK(fixture.frame_count == 1U);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 0U) == 0);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 999U) == 0);
    PROFILE_CHECK(_profile_count(&fixture, 0x701U) == 0U &&
                  _profile_count(&fixture, 0x80U) == 0U);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 1U) == 0);
    PROFILE_CHECK(_profile_count(&fixture, 0x701U) == 1U &&
                  _profile_count(&fixture, 0x80U) == 1U);
#if CANOPEN_ENABLE_304
    PROFILE_CHECK(fixture.frame_count == 5U);
    PROFILE_CHECK(_profile_count(&fixture, 0x101U) == 1U &&
                  _profile_count(&fixture, 0x102U) == 1U);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 9000U) == 0);
    PROFILE_CHECK(fixture.frame_count == 9U);
    PROFILE_CHECK(_profile_count(&fixture, 0x101U) == 2U &&
                  _profile_count(&fixture, 0x102U) == 2U);
    PROFILE_CHECK(_profile_count(&fixture, 0x701U) == 2U &&
                  _profile_count(&fixture, 0x80U) == 2U);
#else
    PROFILE_CHECK(fixture.frame_count == 3U);
#endif
    PROFILE_CHECK(!fixture.frame_overflow);
    return true;
}
#endif

#if CANOPEN_ENABLE_304 && CANOPEN_ENABLE_305
/// @brief 验证波特率静默不会暂停独立的安全看门狗。
/// @return STO 按时激活且所有物理 TX 保持被阻塞时返回 true。
static bool _profile_safety_during_lss(void)
{
    const struct canopen_lss_slave_config lss_config = {
        .node_id = 1U, .vendor_id = 1U, .product_code = 2U,
        .revision_number = 3U, .serial_number = 4U, .on_store = NULL,
        .on_set_baudrate = _profile_apply_baud
    };
    const struct canopen_safety_config safety_config = {
        .srdo_tx_cob_id_1 = 0x101U, .srdo_tx_cob_id_2 = 0x102U,
        .srdo_rx_cob_id_1 = 0x103U, .srdo_rx_cob_id_2 = 0x104U,
        .tx_data_len = 0U, .rx_data_len = 5U, .rx_timeout_ms = 5U,
        .on_safe_state = NULL, .on_srdo_recv = NULL
    };
    const struct canopen_frame global = {
        .id = 0x7E5U, .ide = 0U, .rtr = 0U, .dlc = 8U,
        .payload.bytes = {0x04U, 1U, 0U, 0U, 0U, 0U, 0U, 0U}
    };
    const struct canopen_frame configure = {
        .id = 0x7E5U, .ide = 0U, .rtr = 0U, .dlc = 8U,
        .payload.bytes = {0x13U, 0U, 2U, 0U, 0U, 0U, 0U, 0U}
    };
    const struct canopen_frame activate = {
        .id = 0x7E5U, .ide = 0U, .rtr = 0U, .dlc = 8U,
        .payload.bytes = {0x15U, 100U, 0U, 0U, 0U, 0U, 0U, 0U}
    };
    const struct canopen_frame safety_first = {
        .id = 0x103U, .ide = 0U, .rtr = 0U, .dlc = 8U,
        .payload.bytes = {1U, 0x11U, 0x22U, 0x33U, 0x44U, 0x55U, 0x20U, 0x66U}
    };
    struct profile_fixture fixture;

    PROFILE_CHECK(_profile_setup(&fixture, 1000U));
    PROFILE_CHECK(canopen_lss_slave_init_config(&fixture.slave.lss, &lss_config) == 0);
    canopen_safety_init(&fixture.slave.safety, &safety_config);
    canopen_safety_sto_deactivate(&fixture.slave.safety);
    PROFILE_CHECK(canopen_slave_recv(&fixture.slave, &safety_first) == 0);
    PROFILE_CHECK(fixture.slave.safety.rx_pending);
    PROFILE_CHECK(canopen_slave_recv(&fixture.slave, &global) == 0);
    PROFILE_CHECK(canopen_slave_recv(&fixture.slave, &configure) == 0);
    PROFILE_CHECK(fixture.frame_count == 1U && fixture.frames[0].id == 0x7E4U);
    PROFILE_CHECK(canopen_slave_recv(&fixture.slave, &activate) == 0);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 4999U) == 0);
    PROFILE_CHECK(!canopen_safety_state_get(&fixture.slave.safety));
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 0U) == 0);
    PROFILE_CHECK(!canopen_safety_state_get(&fixture.slave.safety));
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 1U) == 0);
    PROFILE_CHECK(canopen_safety_state_get(&fixture.slave.safety));
    PROFILE_CHECK(!fixture.slave.safety.rx_pending);
    PROFILE_CHECK(fixture.slave.lss.pending_baud && fixture.baud_calls == 0U);
    PROFILE_CHECK(fixture.frame_count == 1U);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 95000U) == 0);
    PROFILE_CHECK(fixture.baud_calls == 1U && fixture.slave.lss.pending_baud);
    PROFILE_CHECK(canopen_safety_state_get(&fixture.slave.safety));
    PROFILE_CHECK(fixture.frame_count == 1U);
    PROFILE_CHECK(canopen_slave_poll(&fixture.slave, 100000U) == 0);
    PROFILE_CHECK(!fixture.slave.lss.pending_baud && fixture.baud_calls == 1U);
    PROFILE_CHECK(canopen_safety_state_get(&fixture.slave.safety));
    PROFILE_CHECK(fixture.frame_count == 1U && !fixture.frame_overflow);
    return true;
}
#endif

/// @brief 通过从站核心运行已启用的可选剖面集成测试。
/// @return 所有已启用的剖面时序与物理输出检查均通过时返回 true。
bool test_profile_integration(void)
{
#if CANOPEN_ENABLE_304
    PROFILE_CHECK(_profile_safety_integration());
#endif
#if CANOPEN_ENABLE_305
    PROFILE_CHECK(_profile_lss_integration());
#endif
#if CANOPEN_ENABLE_304 && CANOPEN_ENABLE_305
    PROFILE_CHECK(_profile_safety_during_lss());
#endif
    return true;
}

#else
typedef int canopen_profile_integration_disabled;
#endif
