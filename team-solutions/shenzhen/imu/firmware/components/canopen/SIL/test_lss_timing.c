/// @file test_lss_timing.c
/// @brief LSS 波特率激活时序与硬件回调回归测试。
#include "canopen_slave_305.h"
#include "canopen_master_305.h"

#if CANOPEN_ENABLE_305

#include <stdio.h>
#include <string.h>

#define LSS_ASSERT(condition) do { \
    if (!(condition)) { \
        printf("LSS timing assertion failed at line %d: %s\n", __LINE__, #condition); \
        return false; \
    } \
} while (0)

struct lss_fixture
{
    struct canopen_lss_slave lss;
    uint32_t calls;
    uint8_t applied_index;
    error_t callback_result;
    bool callback_state_valid;
};

/// @brief 记录一次同步的硬件波特率应用。
/// @param self [in,out] 测试夹具的第一个成员，在该回调期间被借用。
/// @param table_index [in] 标准 CAN 波特率表索引。
/// @return 夹具模拟的硬件结果。
static error_t _lss_apply(struct canopen_lss_slave *self, uint8_t table_index)
{
    struct lss_fixture *fixture = (struct lss_fixture *)self;
    fixture->calls++;
    fixture->applied_index = table_index;
    fixture->callback_state_valid = self->pending_baud &&
        (self->baud_state == CANOPEN_LSS_BAUD_SETTLE);
    return fixture->callback_result;
}

/// @brief 初始化一个独立夹具，可选择是否带其硬件适配器。
/// @param fixture [out] 由当前测试拥有的夹具存储空间。
/// @param with_callback [in] 激活是否具有硬件实现。
/// @return 成功返回 0，或返回初始化错误码。
static error_t _lss_setup(struct lss_fixture *fixture, bool with_callback)
{
    const struct canopen_lss_slave_config config = {
        .node_id = 1U,
        .vendor_id = 0x12345678UL,
        .product_code = 0x9ABCDEF0UL,
        .revision_number = 0x11111111UL,
        .serial_number = 0x22222222UL,
        .on_store = NULL,
        .on_set_baudrate = with_callback ? _lss_apply : NULL,
    };
    (void)memset(fixture, 0, sizeof(*fixture));
    fixture->applied_index = 255U;
    return canopen_lss_slave_init_config(&fixture->lss, &config);
}

/// @brief 投递一个独立的八字节 LSS 请求向量。
/// @param self [in,out] 由测试拥有的已初始化 LSS 实例。
/// @param bytes [in] 借用的八个黄金向量字节。
/// @return LSS 实例消费了该请求时返回 true。
static bool _lss_deliver(struct canopen_lss_slave *self, const uint8_t bytes[8])
{
    struct canopen_frame frame = {0};
    frame.id = 0x7E5U;
    frame.dlc = 8U;
    (void)memcpy(frame.payload.bytes, bytes, 8U);
    return canopen_lss_slave_recv(self, &frame);
}

/// @brief 验证时序、失败处理、选择流程、线上边界与隔离性。
/// @return 所有 LSS 激活回归项均通过时返回 true。
bool test_lss_timing(void)
{
    static const uint8_t global[8] = {0x04U, 1U, 0U, 0U, 0U, 0U, 0U, 0U};
    static const uint8_t waiting[8] = {0x04U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    static const uint8_t configure[8] = {0x13U, 0U, 2U, 0U, 0U, 0U, 0U, 0U};
    static const uint8_t activate[8] = {0x15U, 2U, 0U, 0U, 0U, 0U, 0U, 0U};
    static const uint8_t activate_zero[8] = {0x15U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    static const uint8_t activate_max[8] = {0x15U, 0xFFU, 0xFFU, 0U, 0U, 0U, 0U, 0U};
    static const uint8_t inquire[8] = {0x5EU, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    static const uint8_t select[4][8] = {
        {0x40U, 0x78U, 0x56U, 0x34U, 0x12U, 0U, 0U, 0U},
        {0x41U, 0xF0U, 0xDEU, 0xBCU, 0x9AU, 0U, 0U, 0U},
        {0x42U, 0x11U, 0x11U, 0x11U, 0x11U, 0U, 0U, 0U},
        {0x43U, 0x22U, 0x22U, 0x22U, 0x22U, 0U, 0U, 0U},
    };
    struct lss_fixture first;
    struct lss_fixture second;
    struct canopen_frame frame = {0};

    LSS_ASSERT(_lss_setup(&first, true) == 0);
    LSS_ASSERT(first.lss.baud_state == CANOPEN_LSS_BAUD_IDLE);
    LSS_ASSERT(_lss_deliver(&first.lss, configure));
    LSS_ASSERT(!first.lss.baud_configured);
    LSS_ASSERT(_lss_deliver(&first.lss, global));
    LSS_ASSERT(first.lss.lss_mode && !first.lss.selected);
    LSS_ASSERT(_lss_deliver(&first.lss, activate));
    canopen_lss_slave_poll(&first.lss, UINT32_MAX);
    LSS_ASSERT(!first.lss.pending_baud && first.calls == 0U);
    LSS_ASSERT(_lss_deliver(&first.lss, configure));
    LSS_ASSERT(canopen_lss_slave_send(&first.lss, &frame));
    LSS_ASSERT(frame.id == 0x7E4U);
    LSS_ASSERT(frame.payload.bytes[0] == 0x13U && frame.payload.bytes[1] == 0U);
    canopen_lss_slave_poll(&first.lss, UINT32_MAX);
    LSS_ASSERT(first.calls == 0U && first.lss.elapsed_us == 0U);

    /* 精确命中切换前边界，随后是独立的切换后延时。 */
    LSS_ASSERT(_lss_deliver(&first.lss, activate));
    canopen_lss_slave_poll(&first.lss, 0U);
    canopen_lss_slave_poll(&first.lss, 1999U);
    canopen_lss_slave_poll(&first.lss, 0U);
    LSS_ASSERT(first.calls == 0U && first.lss.pending_baud);
    canopen_lss_slave_poll(&first.lss, 1U);
    LSS_ASSERT(first.calls == 1U && first.applied_index == 2U);
    LSS_ASSERT(first.callback_state_valid && first.lss.pending_baud);
    LSS_ASSERT(first.lss.baud_state == CANOPEN_LSS_BAUD_SETTLE);
    LSS_ASSERT(_lss_deliver(&first.lss, inquire));
    LSS_ASSERT(!canopen_lss_slave_send(&first.lss, &frame));
    LSS_ASSERT(_lss_deliver(&first.lss, activate_zero));
    canopen_lss_slave_poll(&first.lss, 0U);
    canopen_lss_slave_poll(&first.lss, 1999U);
    LSS_ASSERT(first.calls == 1U && first.lss.pending_baud);
    canopen_lss_slave_poll(&first.lss, 1U);
    LSS_ASSERT(first.lss.baud_state == CANOPEN_LSS_BAUD_COMPLETE);
    LSS_ASSERT(!first.lss.pending_baud && first.lss.baud_result == 0);
    canopen_lss_slave_poll(&first.lss, UINT32_MAX);
    LSS_ASSERT(first.calls == 1U);
    LSS_ASSERT(_lss_deliver(&first.lss, inquire));
    LSS_ASSERT(canopen_lss_slave_send(&first.lss, &frame));

    /* 过冲不得把物理切换之前的时间重复计入。 */
    LSS_ASSERT(_lss_deliver(&first.lss, activate));
    canopen_lss_slave_poll(&first.lss, UINT32_MAX);
    LSS_ASSERT(first.calls == 2U && first.lss.pending_baud);
    canopen_lss_slave_poll(&first.lss, 0U);
    canopen_lss_slave_poll(&first.lss, 1999U);
    LSS_ASSERT(first.lss.pending_baud);
    canopen_lss_slave_poll(&first.lss, 1U);
    LSS_ASSERT(!first.lss.pending_baud && first.calls == 2U);

    LSS_ASSERT(_lss_deliver(&first.lss, activate_zero));
    canopen_lss_slave_poll(&first.lss, 0U);
    LSS_ASSERT(first.calls == 3U && !first.lss.pending_baud);
    LSS_ASSERT(first.lss.baud_state == CANOPEN_LSS_BAUD_COMPLETE);

    /* 硬件失败是可见的、仅触发一次，并且可显式重试。 */
    first.callback_result = -ENODEV;
    LSS_ASSERT(_lss_deliver(&first.lss, activate));
    canopen_lss_slave_poll(&first.lss, 2000U);
    LSS_ASSERT(first.calls == 4U && !first.lss.pending_baud);
    LSS_ASSERT(first.lss.baud_state == CANOPEN_LSS_BAUD_FAILED);
    LSS_ASSERT(first.lss.baud_result == -ENODEV);
    canopen_lss_slave_poll(&first.lss, UINT32_MAX);
    LSS_ASSERT(first.calls == 4U);
    first.callback_result = 0;
    LSS_ASSERT(_lss_deliver(&first.lss, activate_zero));
    canopen_lss_slave_poll(&first.lss, 0U);
    LSS_ASSERT(first.calls == 5U && first.lss.baud_result == 0);
    LSS_ASSERT(first.lss.baud_state == CANOPEN_LSS_BAUD_COMPLETE);

    LSS_ASSERT(_lss_setup(&second, false) == 0);
    LSS_ASSERT(_lss_deliver(&second.lss, global));
    LSS_ASSERT(_lss_deliver(&second.lss, configure));
    LSS_ASSERT(_lss_deliver(&second.lss, activate_zero));
    canopen_lss_slave_poll(&second.lss, 0U);
    LSS_ASSERT(second.lss.baud_state == CANOPEN_LSS_BAUD_FAILED);
    LSS_ASSERT(second.lss.baud_result == -ENOSYS);
    LSS_ASSERT(!second.lss.pending_baud && first.calls == 5U);

    /* 完整的 uint16_t 毫秒延时可由该微秒阈值容纳。 */
    LSS_ASSERT(_lss_deliver(&first.lss, activate_max));
    canopen_lss_slave_poll(&first.lss, 65534999UL);
    LSS_ASSERT(first.calls == 5U);
    canopen_lss_slave_poll(&first.lss, 1U);
    LSS_ASSERT(first.calls == 6U && first.lss.pending_baud);
    canopen_lss_slave_poll(&first.lss, 65534999UL);
    LSS_ASSERT(first.lss.pending_baud);
    canopen_lss_slave_poll(&first.lss, 1U);
    LSS_ASSERT(!first.lss.pending_baud);

    /* 选择模式要求四个字段全部正确且顺序正确。 */
    LSS_ASSERT(_lss_deliver(&first.lss, waiting));
    LSS_ASSERT(_lss_deliver(&first.lss, select[3]));
    LSS_ASSERT(!first.lss.lss_mode && !first.lss.selected);
    LSS_ASSERT(_lss_deliver(&first.lss, select[0]));
    LSS_ASSERT(_lss_deliver(&first.lss, select[2]));
    LSS_ASSERT(_lss_deliver(&first.lss, select[3]));
    LSS_ASSERT(!first.lss.lss_mode && !first.lss.selected);
    for (uint8_t field = 0U; field < 4U; field++)
    {
        LSS_ASSERT(_lss_deliver(&first.lss, select[field]));
    }
    LSS_ASSERT(first.lss.lss_mode && first.lss.selected);

    /* 穷举所有 DLC 取值，在调度之前拒绝畸形帧。 */
    for (uint16_t dlc = 0U; dlc <= UINT8_MAX; dlc++)
    {
        LSS_ASSERT(_lss_setup(&second, true) == 0);
        LSS_ASSERT(_lss_deliver(&second.lss, global));
        LSS_ASSERT(_lss_deliver(&second.lss, configure));
        (void)memset(&frame, 0, sizeof(frame));
        frame.id = CANOPEN_LSS_COB_ID_RX;
        frame.dlc = (uint8_t)dlc;
        (void)memcpy(frame.payload.bytes, activate_zero, 8U);
        LSS_ASSERT(canopen_lss_slave_recv(&second.lss, &frame) == (dlc == 8U));
        canopen_lss_slave_poll(&second.lss, 0U);
        LSS_ASSERT(second.calls == ((dlc == 8U) ? 1U : 0U));
        LSS_ASSERT(_lss_deliver(&second.lss, activate_zero));
        canopen_lss_slave_poll(&second.lss, 0U);
        LSS_ASSERT(second.calls == ((dlc == 8U) ? 2U : 1U));
    }

    /* 穷举受支持/保留的表索引，并校验管理器向量。 */
    for (uint16_t index = 0U; index <= UINT8_MAX; index++)
    {
        bool supported = (index <= 8U) && (index != 5U);
        LSS_ASSERT(_lss_setup(&second, true) == 0);
        LSS_ASSERT(_lss_deliver(&second.lss, global));
        canopen_lss_master_configure_bit_timing((uint8_t)index, &frame);
        LSS_ASSERT(frame.id == 0x7E5U);
        LSS_ASSERT(frame.payload.bytes[1] == 0U);
        LSS_ASSERT(frame.payload.bytes[2] == (uint8_t)index);
        LSS_ASSERT(canopen_lss_slave_recv(&second.lss, &frame));
        LSS_ASSERT(canopen_lss_slave_send(&second.lss, &frame));
        LSS_ASSERT(frame.id == 0x7E4U);
        LSS_ASSERT(frame.payload.bytes[0] == 0x13U);
        LSS_ASSERT(frame.payload.bytes[1] == (supported ? 0U : 1U));
        LSS_ASSERT(_lss_deliver(&second.lss, activate_zero));
        canopen_lss_slave_poll(&second.lss, 0U);
        LSS_ASSERT(second.calls == (supported ? 1U : 0U));
        if (supported)
        {
            LSS_ASSERT(second.applied_index == (uint8_t)index);
        }
    }
    LSS_ASSERT(first.calls == 6U);

    /* 交错活动的实例不得消耗彼此的时间预算。 */
    LSS_ASSERT(_lss_setup(&second, true) == 0);
    LSS_ASSERT(_lss_deliver(&second.lss, global));
    LSS_ASSERT(_lss_deliver(&second.lss, configure));
    LSS_ASSERT(_lss_deliver(&second.lss, activate));
    LSS_ASSERT(_lss_deliver(&first.lss, activate));
    canopen_lss_slave_poll(&first.lss, 2000U);
    canopen_lss_slave_poll(&second.lss, 1999U);
    LSS_ASSERT(first.calls == 7U && second.calls == 0U);
    canopen_lss_slave_poll(&first.lss, 2000U);
    canopen_lss_slave_poll(&second.lss, 1U);
    LSS_ASSERT(!first.lss.pending_baud && second.lss.pending_baud);
    LSS_ASSERT(second.calls == 1U);
    canopen_lss_slave_poll(&second.lss, 2000U);
    LSS_ASSERT(!second.lss.pending_baud);

    /* 不受支持的表选择器会以可见方式失败，并允许后续有效恢复。 */
    for (uint16_t table = 1U; table <= UINT8_MAX; table++)
    {
        LSS_ASSERT(_lss_setup(&second, true) == 0);
        LSS_ASSERT(_lss_deliver(&second.lss, global));
        canopen_lss_master_configure_bit_timing(2U, &frame);
        frame.payload.bytes[1] = (uint8_t)table;
        LSS_ASSERT(canopen_lss_slave_recv(&second.lss, &frame));
        LSS_ASSERT(!second.lss.baud_configured);
        LSS_ASSERT(canopen_lss_slave_send(&second.lss, &frame));
        LSS_ASSERT(frame.payload.bytes[1] == 1U);
        LSS_ASSERT(_lss_deliver(&second.lss, configure));
        LSS_ASSERT(_lss_deliver(&second.lss, activate_zero));
        canopen_lss_slave_poll(&second.lss, 0U);
        LSS_ASSERT(second.calls == 1U);
    }

    /* 重新初始化会先拷贝配置并完成校验，之后才修改对象。 */
    struct canopen_lss_slave_config config = first.lss.config;
    config.node_id = 0U;
    LSS_ASSERT(canopen_lss_slave_init_config(&first.lss, &config) == EINVAL);
    LSS_ASSERT(first.lss.node_id == 1U);
    config.node_id = 128U;
    LSS_ASSERT(canopen_lss_slave_init_config(&first.lss, &config) == EINVAL);
    config.node_id = 255U;
    LSS_ASSERT(canopen_lss_slave_init_config(&first.lss, &config) == 0);
    LSS_ASSERT(first.lss.node_id == 255U && !first.lss.baud_configured);
    config.node_id = 2U;
    LSS_ASSERT(first.lss.node_id == 255U);
#if CANOPEN_ASSERT_MODE == CANOPEN_ASSERT_MODE_RETURN
    LSS_ASSERT(canopen_lss_slave_init_config(NULL, &config) == EINVAL);
    LSS_ASSERT(canopen_lss_slave_init_config(&first.lss, NULL) == EINVAL);
#endif
    return true;
}

#ifdef CANOPEN_LSS_TIMING_STANDALONE
/// @brief 运行独立的 LSS 时序回归可执行程序。
/// @return 成功返回 0，任一回归项失败返回 1。
int main(void)
{
    bool passed = test_lss_timing();
    printf("LSS timing: %s\n", passed ? "PASS" : "FAIL");
    return passed ? 0 : 1;
}
#endif

#else
typedef int canopen_lss_timing_disabled;
#endif
