/// @file test_safety_timing.c
/// @brief 面向安全帧对的精确经过时间与有界帧回归测试。
#include "../canopen_slave_304.h"

#if CANOPEN_ENABLE_304

#include <stdio.h>
#include <string.h>

#define SAFETY_CHECK(condition)                                                \
    do                                                                        \
    {                                                                         \
        if (!(condition))                                                     \
        {                                                                     \
            (void)printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
            return false;                                                     \
        }                                                                     \
    } while (0)

static uint32_t _safe_count;
static uint32_t _valid_count;
static uint32_t _invalid_count;
static bool _last_safe;
static uint8_t _received_length;
static uint8_t _received_data[8];

static const uint8_t _application_data[5] = {0x11U, 0x22U, 0x33U, 0x44U, 0x55U};
static const struct canopen_frame _first_frame = {
    .id = 0x103U, .ide = 0U, .rtr = 0U, .dlc = 8U,
    .payload.bytes = {0x01U, 0x11U, 0x22U, 0x33U, 0x44U, 0x55U, 0x20U, 0x66U}
};
static const struct canopen_frame _second_frame = {
    .id = 0x104U, .ide = 0U, .rtr = 0U, .dlc = 8U,
    .payload.bytes = {0x01U, 0x11U, 0x22U, 0x33U, 0x44U, 0x55U, 0xDFU, 0x99U}
};

/// @brief 记录每一次可观测的安全状态迁移。
/// @param safe [in] 同步传递的新 STO 状态。
static void _safety_state_record(bool safe)
{
    _last_safe = safe;
    if (!safe)
    {
        return;
    }
    _safe_count++;
}

/// @brief 记录一对完整的、通过校验或被拒绝的帧对。
/// @param data [in] 借用的回调负载，在返回前被拷贝。
/// @param len [in] 负载中的应用字节数。
/// @param valid [in] 该帧对是否通过交叉校验。
static void _safety_data_record(const uint8_t *data, uint8_t len, bool valid)
{
    _received_length = len;
    (void)memcpy(_received_data, data, len);
    if (valid)
    {
        _valid_count++;
        return;
    }
    _invalid_count++;
}

/// @brief 初始化一个处于 STO 之外的五字节帧对接收器与发送器。
/// @param safety [out] 为本用例初始化的、由调用方拥有的测试实例。
/// @param timeout_ms [in] 完整帧对与部分帧对的超时时间，单位毫秒。
static void _safety_setup(struct canopen_safety *safety, uint32_t timeout_ms)
{
    const struct canopen_safety_config config = {
        .srdo_tx_cob_id_1 = 0x101U, .srdo_tx_cob_id_2 = 0x102U,
        .srdo_rx_cob_id_1 = 0x103U, .srdo_rx_cob_id_2 = 0x104U,
        .tx_data_len = 5U, .rx_data_len = 5U, .rx_timeout_ms = timeout_ms,
        .on_safe_state = _safety_state_record,
        .on_srdo_recv = _safety_data_record
    };
    canopen_safety_init(safety, &config);
    canopen_safety_data_set(safety, _application_data, 5U);
    canopen_safety_sto_deactivate(safety);
    _safe_count = 0U;
    _valid_count = 0U;
    _invalid_count = 0U;
    _last_safe = false;
    _received_length = 0U;
    (void)memset(_received_data, 0, sizeof(_received_data));
}

/// @brief 验证零步长、精确 RX 过期，以及使用真实帧对时的恢复。
/// @return 所有接收定时器不变量均成立时返回 true。
static bool _safety_rx_boundaries(void)
{
    struct canopen_safety safety;
    unsigned char snapshot[sizeof(safety)];

    _safety_setup(&safety, 10U);
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_first_frame));
    (void)memcpy(snapshot, &safety, sizeof(safety));
    for (uint32_t index = 0U; index < 1000U; index++)
    {
        canopen_safety_poll(&safety, 0U);
    }
    SAFETY_CHECK(memcmp(snapshot, &safety, sizeof(safety)) == 0);
    SAFETY_CHECK(_valid_count == 0U && _safe_count == 0U);
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_second_frame));
    SAFETY_CHECK(_valid_count == 1U && _invalid_count == 0U);
    SAFETY_CHECK(_received_length == 5U &&
                 memcmp(_received_data, _application_data, 5U) == 0);
    canopen_safety_poll(&safety, 9999U);
    SAFETY_CHECK(!canopen_safety_state_get(&safety));
    canopen_safety_poll(&safety, 0U);
    SAFETY_CHECK(!canopen_safety_state_get(&safety));
    canopen_safety_poll(&safety, 1U);
    SAFETY_CHECK(canopen_safety_state_get(&safety) && _safe_count == 1U);
    canopen_safety_poll(&safety, UINT32_MAX);
    SAFETY_CHECK(_safe_count == 1U && _last_safe);

    _safety_setup(&safety, 10U);
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_first_frame));
    canopen_safety_poll(&safety, 9999U);
    SAFETY_CHECK(safety.rx_pending && _safe_count == 0U);
    canopen_safety_poll(&safety, 1U);
    SAFETY_CHECK(!safety.rx_pending && _safe_count == 1U);
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_second_frame));
    SAFETY_CHECK(_valid_count == 0U);
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_first_frame));
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_second_frame));
    SAFETY_CHECK(_valid_count == 1U && safety.rx_elapsed_us == 0U);
    SAFETY_CHECK(canopen_safety_state_get(&safety));
    canopen_safety_sto_deactivate(&safety);
    canopen_safety_poll(&safety, 9999U);
    SAFETY_CHECK(!canopen_safety_state_get(&safety));
    canopen_safety_poll(&safety, 1U);
    SAFETY_CHECK(canopen_safety_state_get(&safety) && _safe_count == 2U);
    return true;
}

/// @brief 验证不完整报文无法推迟有效帧对看门狗。
/// @return 不完整与被拒绝的报文从不刷新该看门狗时返回 true。
static bool _safety_partial_traffic(void)
{
    struct canopen_safety safety;
    struct canopen_frame invalid_second = _second_frame;
    unsigned char snapshot[sizeof(safety)];

    _safety_setup(&safety, 2U);
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_first_frame));
    canopen_safety_poll(&safety, 1000U);
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_first_frame));
    SAFETY_CHECK(safety.rx_elapsed_us == 1000U && safety.rx_pair_elapsed_us == 0U);
    canopen_safety_poll(&safety, 1000U);
    SAFETY_CHECK(safety.rx_pending && safety.rx_pair_elapsed_us == 1000U);
    SAFETY_CHECK(canopen_safety_state_get(&safety) && _safe_count == 1U);
    canopen_safety_poll(&safety, 1000U);
    SAFETY_CHECK(!safety.rx_pending && _safe_count == 1U);

    _safety_setup(&safety, 2U);
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_second_frame));
    (void)memcpy(snapshot, &safety, sizeof(safety));
    canopen_safety_poll(&safety, 0U);
    SAFETY_CHECK(memcmp(snapshot, &safety, sizeof(safety)) == 0);
    SAFETY_CHECK(!canopen_safety_state_get(&safety) && _valid_count == 0U);
    canopen_safety_poll(&safety, 1U);
    SAFETY_CHECK(canopen_safety_state_get(&safety) && _safe_count == 1U);

    _safety_setup(&safety, 2U);
    canopen_safety_poll(&safety, 1000U);
    invalid_second.payload.bytes[6] = 0U;
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_first_frame));
    SAFETY_CHECK(_canopen_safety_recv(&safety, &invalid_second));
    SAFETY_CHECK(_invalid_count == 1U && _valid_count == 0U);
    SAFETY_CHECK(safety.rx_elapsed_us == 1000U && _safe_count == 1U);
    return true;
}

/// @brief 验证大毫秒量级配置与被禁用的 RX 定时器。
/// @return 换算与累加保持完整范围时返回 true。
static bool _safety_large_timeouts(void)
{
    struct canopen_safety safety;

    _safety_setup(&safety, UINT32_MAX);
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_first_frame));
    for (uint32_t index = 0U; index < 999U; index++)
    {
        canopen_safety_poll(&safety, UINT32_MAX);
    }
    canopen_safety_poll(&safety, UINT32_MAX - 1U);
    SAFETY_CHECK(!canopen_safety_state_get(&safety) && safety.rx_pending);
    SAFETY_CHECK(safety.rx_elapsed_us == (uint64_t)UINT32_MAX * 1000U - 1U);
    canopen_safety_poll(&safety, 1U);
    SAFETY_CHECK(canopen_safety_state_get(&safety) && !safety.rx_pending);
    SAFETY_CHECK(_safe_count == 1U);
    canopen_safety_poll(&safety, UINT32_MAX);
    SAFETY_CHECK(safety.rx_elapsed_us == (uint64_t)UINT32_MAX * 1000U);
    SAFETY_CHECK(_safe_count == 1U);

    _safety_setup(&safety, 0U);
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_first_frame));
    canopen_safety_poll(&safety, UINT32_MAX);
    SAFETY_CHECK(safety.rx_pending && !canopen_safety_state_get(&safety));
    SAFETY_CHECK(_canopen_safety_recv(&safety, &_second_frame));
    SAFETY_CHECK(_valid_count == 1U && _safe_count == 0U);
    canopen_safety_poll(&safety, UINT32_MAX);
    SAFETY_CHECK(!canopen_safety_state_get(&safety));
    return true;
}

/// @brief 验证 TX 周期余量、超大步长与精确的黄金字节。
/// @return 经过时间最多调度一对帧并保持相位时返回 true。
static bool _safety_tx_timing(void)
{
    struct canopen_safety safety;
    struct canopen_frame frame = {0};
    unsigned char snapshot[sizeof(safety)];

    _safety_setup(&safety, 0U);
    canopen_safety_poll(&safety, 9999U);
    SAFETY_CHECK(!safety.tx_pending_1 && !safety.tx_pending_2);
    canopen_safety_poll(&safety, 1U);
    SAFETY_CHECK(safety.tx_pending_1 && safety.tx_pending_2);
    _canopen_safety_send(&safety, &frame);
    SAFETY_CHECK(frame.id == 0x101U && frame.dlc == 8U &&
                 memcmp(frame.payload.bytes, _first_frame.payload.bytes, 8U) == 0);
    _canopen_safety_send(&safety, &frame);
    SAFETY_CHECK(frame.id == 0x102U &&
                 memcmp(frame.payload.bytes, _second_frame.payload.bytes, 8U) == 0);
    SAFETY_CHECK(!safety.tx_pending_1 && !safety.tx_pending_2);
    canopen_safety_poll(&safety, 15000U);
    SAFETY_CHECK(safety.tx_sequence == 2U && safety.tx_elapsed_us == 5000U);
    (void)memcpy(snapshot, &safety, sizeof(safety));
    canopen_safety_poll(&safety, 0U);
    SAFETY_CHECK(memcmp(snapshot, &safety, sizeof(safety)) == 0);
    _canopen_safety_send(&safety, &frame);
    _canopen_safety_send(&safety, &frame);
    canopen_safety_poll(&safety, 4999U);
    SAFETY_CHECK(safety.tx_sequence == 2U && !safety.tx_pending_1);
    canopen_safety_poll(&safety, 1U);
    SAFETY_CHECK(safety.tx_sequence == 3U && safety.tx_pending_1);
    canopen_safety_poll(&safety, UINT32_MAX);
    SAFETY_CHECK(safety.tx_sequence == 4U && safety.tx_elapsed_us == 7295U);
    return true;
}

/// @brief 穷举按字节计的负载上限，并在长度被拒后恢复。
/// @return 没有任何无效长度产生残缺或超长帧时返回 true。
static bool _safety_payload_limits(void)
{
    struct canopen_safety safety;
    struct canopen_safety_config config;
    struct canopen_frame frame;
    unsigned char snapshot[sizeof(safety)];
    uint8_t data[UINT8_MAX] = {0};

    _safety_setup(&safety, 0U);
    config = safety.config;
    for (uint16_t length = 0U; length <= UINT8_MAX; length++)
    {
        _safety_setup(&safety, 0U);
        (void)memcpy(snapshot, &safety, sizeof(safety));
        canopen_safety_data_set(&safety, data, (uint8_t)length);
        if (length == 0U || length > 5U)
        {
            SAFETY_CHECK(memcmp(snapshot, &safety, sizeof(safety)) == 0);
        }
        else
        {
            SAFETY_CHECK(safety.tx_data_len == length);
            canopen_safety_poll(&safety, 10000U);
            _canopen_safety_send(&safety, &frame);
            SAFETY_CHECK(frame.dlc == 8U && frame.id == 0x101U);
        }
        config.tx_data_len = (uint8_t)length;
        canopen_safety_init(&safety, &config);
        SAFETY_CHECK(safety.initialized == (length <= 5U));
        config.tx_data_len = 5U;
        config.rx_data_len = (uint8_t)length;
        canopen_safety_init(&safety, &config);
        SAFETY_CHECK(safety.initialized == (length <= 5U));
        config.rx_data_len = 5U;
        canopen_safety_init(&safety, &config);
        SAFETY_CHECK(_canopen_safety_recv(&safety, &_first_frame));
        SAFETY_CHECK(_canopen_safety_recv(&safety, &_second_frame));
    }
    return true;
}

/// @brief 运行专门的安全时序与有界编解码回归测试组。
/// @return 零值、精确、超大、禁用与恢复等用例均通过时返回 true。
bool test_safety_timing(void)
{
    SAFETY_CHECK(_safety_rx_boundaries());
    SAFETY_CHECK(_safety_partial_traffic());
    SAFETY_CHECK(_safety_large_timeouts());
    SAFETY_CHECK(_safety_tx_timing());
    SAFETY_CHECK(_safety_payload_limits());
    return true;
}

#else
typedef int canopen_safety_timing_disabled;
#endif
