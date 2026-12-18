/// @file  test_stress.c
/// @brief 十亿次迭代的 J1939 CAN 与定时器压力测试战役。

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "base.h"
#include "compat.h"
#include "j1939.h"

#define STRESS_ITERATIONS UINT64_C(1000000000)
#define STRESS_LOCAL_ADDRESS 0x80U
#define STRESS_PDU2_FORMAT_MIN 240U
#define STRESS_ID_BITS 29U
#define STRESS_PGN_BITS 18U
#define STRESS_ID_VIEW_OFFSET (32U - STRESS_ID_BITS)
#define STRESS_PGN_VIEW_OFFSET (32U - STRESS_PGN_BITS)
#define STRESS_ID_PRIORITY_OFFSET 0U
#define STRESS_ID_EDP_OFFSET 3U
#define STRESS_ID_DP_OFFSET 4U
#define STRESS_ID_PF_OFFSET 5U
#define STRESS_ID_PS_OFFSET 13U
#define STRESS_ID_SA_OFFSET 21U
#define STRESS_PGN_EDP_OFFSET 0U
#define STRESS_PGN_DP_OFFSET 1U
#define STRESS_PGN_PF_OFFSET 2U
#define STRESS_PGN_PS_OFFSET 10U
#define STRESS_TP_CM_RTS 0x10U
#define STRESS_TP_CM_BAM 0x20U
#define STRESS_TP_CM_ABORT 0xFFU
#define STRESS_T2_TIMEOUT_US 1250000U
#define STRESS_BUFFER_IDLE 0U

/// @brief 推进一个满周期 32 位确定性随机序列。
/// @details state 参数必须是稳定的 uint32_t 左值。
#define STRESS_RANDOM_NEXT(state)                                             \
    ((state) = (uint32_t)((state) * UINT32_C(1664525) +                       \
                          UINT32_C(1013904223)))

#define STRESS_ASSERT(condition, seed, iteration, category, message)          \
    do                                                                        \
    {                                                                         \
        if (!(condition))                                                     \
        {                                                                     \
            (void)printf("FAIL: %s seed=%" PRIu32 " iteration=%" PRIu64    \
                         " invariant=%s\n",                                  \
                         (category), (seed), (uint64_t)(iteration),           \
                         (message));                                          \
            return false;                                                     \
        }                                                                     \
    } while (0)

/// @brief J1939 ID 布局：从最高位到最低位依次为 priority、EDP、DP、PF、PS 和 SA。
#define STRESS_PGN_FIELD(pgn, offset, width)                                  \
    ((uint8_t)U32_GET_FIELD(CPU_TO_BE32((uint32_t)(pgn)),                     \
                            STRESS_PGN_VIEW_OFFSET + (offset), (width)))

#pragma pack(push, 1)
struct stress_pgn_view
{
    uint16_t low;
    uint8_t page;
};

union stress_tp_cm_view
{
    uint8_t bytes[J1939_CAN_DATA_SIZE];
    struct
    {
        uint8_t control;
        uint16_t length;
        uint8_t packet_count;
        uint8_t max_block_size;
        struct stress_pgn_view pgn;
    } start;
    struct
    {
        uint8_t control;
        uint8_t reason;
        uint8_t reserved[3];
        struct stress_pgn_view pgn;
    } abort;
};

union stress_tp_dt_view
{
    uint8_t bytes[J1939_CAN_DATA_SIZE];
    struct
    {
        uint8_t sequence;
        uint8_t payload[J1939_TP_PACKET_DATA_SIZE];
    } packet;
};
#pragma pack(pop)

_Static_assert(sizeof(struct stress_pgn_view) == 3U,
               "stress PGN view must be three bytes");
_Static_assert(offsetof(struct stress_pgn_view, page) == 2U,
               "stress PGN page offset mismatch");
_Static_assert(sizeof(union stress_tp_cm_view) == J1939_CAN_DATA_SIZE,
               "stress TP.CM view must be eight bytes");
_Static_assert(offsetof(union stress_tp_cm_view, start.length) == 1U,
               "stress TP.CM length offset mismatch");
_Static_assert(offsetof(union stress_tp_cm_view, start.pgn) == 5U,
               "stress TP.CM PGN offset mismatch");
_Static_assert(sizeof(union stress_tp_dt_view) == J1939_CAN_DATA_SIZE,
               "stress TP.DT view must be eight bytes");
_Static_assert(offsetof(union stress_tp_dt_view, packet.payload) == 1U,
               "stress TP.DT payload offset mismatch");

static uint64_t _send_count;
static uint64_t _message_count;
static uint64_t _error_count;
static bool _callback_failed;
static bool _message_expected;
static struct
{
    uint32_t pgn;
    uint8_t priority;
    uint8_t source_address;
    uint8_t destination_address;
    uint16_t length;
    uint8_t data[9];
} _expected_message;

/// @brief 统计一帧同步提交的 CAN 帧。
/// @param frame [in] 帧仅在本次回调期间被借用。
/// @return 返回 0 表示接受每一帧所提交的帧。
static error_t _on_send(const struct j1939_frame *frame)
{
    if ((frame == NULL) || (frame->ide != 1U) ||
        (frame->rtr != 0U) || (frame->dlc > J1939_CAN_DATA_SIZE))
    {
        _callback_failed = true;
    }
    _send_count++;
    return 0;
}

/// @brief 校验压力测试战役期间投递的一条预期消息。
/// @param self [in,out] 投递该消息的协议对象。
/// @param message [in] 消息及其数据仅在本次回调期间被借用。
static void _on_message(j1939_t self, const struct j1939_message *message)
{
    (void)self;
    if ((!_message_expected) || (message == NULL) ||
        (message->pgn != _expected_message.pgn) ||
        (message->priority != _expected_message.priority) ||
        (message->source_address != _expected_message.source_address) ||
        (message->destination_address !=
         _expected_message.destination_address) ||
        (message->length != _expected_message.length) ||
        ((_expected_message.length > 0U) &&
         ((message->data == NULL) ||
          (memcmp(message->data, _expected_message.data,
                  _expected_message.length) != 0))))
    {
        _callback_failed = true;
    }
    _message_count++;
}

/// @brief 统计一次异步协议失败。
/// @param self [in,out] 报告该失败的协议对象。
/// @param error [in] 异步 errno 值。
/// @param pgn [in] 与该失败关联的规范化 PGN。
static void _on_error(j1939_t self, error_t error, uint32_t pgn)
{
    (void)self;
    if ((error == 0) || (pgn > J1939_PGN_MASK))
    {
        _callback_failed = true;
    }
    _error_count++;
}

/// @brief 使用位宽匹配的位宏构造一个 29 位 J1939 CAN 标识符。
/// @param priority [in] CAN 标识符优先级，取值范围 0..7。
/// @param pgn [in] 规范化的参数组编号。
/// @param destination [in] PDU1 所用的目标地址。
/// @param source [in] 源地址。
/// @return 编码后的 29 位 CAN 标识符。
static uint32_t _make_id(uint8_t priority, uint32_t pgn,
                         uint8_t destination, uint8_t source)
{
    uint32_t id_view = 0U;
    const uint8_t pdu_format =
        STRESS_PGN_FIELD(pgn, STRESS_PGN_PF_OFFSET, 8U);
    const uint8_t pdu_specific =
        (pdu_format < STRESS_PDU2_FORMAT_MIN)
            ? destination
            : STRESS_PGN_FIELD(pgn, STRESS_PGN_PS_OFFSET, 8U);

    (void)U32_SET_FIELD(id_view,
                        STRESS_ID_VIEW_OFFSET + STRESS_ID_PRIORITY_OFFSET,
                        3U, priority);
    (void)U32_SET_FIELD(id_view,
                        STRESS_ID_VIEW_OFFSET + STRESS_ID_EDP_OFFSET,
                        1U, STRESS_PGN_FIELD(pgn,
                                             STRESS_PGN_EDP_OFFSET, 1U));
    (void)U32_SET_FIELD(id_view,
                        STRESS_ID_VIEW_OFFSET + STRESS_ID_DP_OFFSET,
                        1U, STRESS_PGN_FIELD(pgn,
                                             STRESS_PGN_DP_OFFSET, 1U));
    (void)U32_SET_FIELD(id_view,
                        STRESS_ID_VIEW_OFFSET + STRESS_ID_PF_OFFSET,
                        8U, pdu_format);
    (void)U32_SET_FIELD(id_view,
                        STRESS_ID_VIEW_OFFSET + STRESS_ID_PS_OFFSET,
                        8U, pdu_specific);
    (void)U32_SET_FIELD(id_view,
                        STRESS_ID_VIEW_OFFSET + STRESS_ID_SA_OFFSET,
                        8U, source);
    return BE32_TO_CPU(id_view);
}

/// @brief 执行十亿次有效的随机化直接帧解析操作。
/// @return 每一帧都恰好投递一次时返回 true，否则返回 false。
static bool _stress_valid_random_frames(void)
{
    const uint32_t seed = UINT32_C(0x4A193901);
    uint32_t random_state = seed;
    struct j1939 object;
    const struct j1939_config config = {
        .addr = STRESS_LOCAL_ADDRESS,
        .on_send = _on_send,
        .on_message = _on_message,
        .on_error = _on_error,
    };
    uint64_t iteration;

    _send_count = 0U;
    _message_count = 0U;
    _error_count = 0U;
    _callback_failed = false;
    _message_expected = false;
    STRESS_ASSERT(j1939_init(&object, &config) == 0, seed, 0U,
                  "valid-random-frame", "initialization");
    (void)printf("valid-random-frame seed=%" PRIu32 " iterations=%" PRIu64
                 "\n", seed, STRESS_ITERATIONS);

    for (iteration = 0U; iteration < STRESS_ITERATIONS; iteration++)
    {
        struct j1939_frame frame = {
            .id = 0U,
            .ide = 1U,
            .rtr = 0U,
            .dlc = 0U,
            .data = {0U},
        };
        uint32_t pgn_view = 0U;
        const uint32_t fields = STRESS_RANDOM_NEXT(random_state);
        const uint8_t priority = (uint8_t)(fields % 8U);
        uint8_t source =
            (uint8_t)(STRESS_RANDOM_NEXT(random_state) % J1939_NULL_ADDRESS);
        const uint8_t pdu_format =
            (uint8_t)(STRESS_PDU2_FORMAT_MIN +
                      (STRESS_RANDOM_NEXT(random_state) % 16U));
        const uint8_t pdu_specific =
            (uint8_t)STRESS_RANDOM_NEXT(random_state);
        uint32_t random_data[2];
        uint32_t pgn;

        if (source == STRESS_LOCAL_ADDRESS)
        {
            source = (uint8_t)(source + 1U);
        }
        (void)U32_SET_FIELD(
            pgn_view, STRESS_PGN_VIEW_OFFSET + STRESS_PGN_EDP_OFFSET,
            2U, 0U);
        (void)U32_SET_FIELD(
            pgn_view, STRESS_PGN_VIEW_OFFSET + STRESS_PGN_PF_OFFSET,
            8U, pdu_format);
        (void)U32_SET_FIELD(
            pgn_view, STRESS_PGN_VIEW_OFFSET + STRESS_PGN_PS_OFFSET,
            8U, pdu_specific);
        pgn = BE32_TO_CPU(pgn_view);
        frame.id = _make_id(priority, pgn, J1939_GLOBAL_ADDRESS, source);
        frame.dlc =
            (uint8_t)(STRESS_RANDOM_NEXT(random_state) %
                      (J1939_CAN_DATA_SIZE + 1U));
        random_data[0] = STRESS_RANDOM_NEXT(random_state);
        random_data[1] = STRESS_RANDOM_NEXT(random_state);
        (void)memcpy(frame.data, random_data, sizeof(frame.data));

        _expected_message.pgn = pgn;
        _expected_message.priority = priority;
        _expected_message.source_address = source;
        _expected_message.destination_address = J1939_GLOBAL_ADDRESS;
        _expected_message.length = frame.dlc;
        (void)memcpy(_expected_message.data, frame.data, frame.dlc);
        _message_expected = true;
        STRESS_ASSERT(j1939_on_recv(&object, &frame) == 0, seed, iteration,
                      "valid-random-frame", "parser return");
        _message_expected = false;
        STRESS_ASSERT((!_callback_failed) &&
                          (_message_count == (iteration + 1U)) &&
                          (_send_count == 0U) && (_error_count == 0U) &&
                          (object.pool[0].owner == STRESS_BUFFER_IDLE),
                      seed, iteration, "valid-random-frame",
                      "delivery and state convergence");
    }

    return true;
}

/// @brief 执行十亿次非法 ID 拒绝与即时恢复循环。
/// @return 每一个非法 ID 都被拒绝且恢复成功时返回 true。
static bool _stress_invalid_identifiers(void)
{
    const uint32_t seed = UINT32_C(0x4A193902);
    uint32_t random_state = seed;
    struct j1939 object;
    const struct j1939_config config = {
        .addr = STRESS_LOCAL_ADDRESS,
        .on_send = _on_send,
        .on_message = _on_message,
        .on_error = _on_error,
    };
    const uint32_t recovery_pgn = UINT32_C(0x00FE00);
    uint64_t iteration;

    _send_count = 0U;
    _message_count = 0U;
    _error_count = 0U;
    _callback_failed = false;
    _message_expected = false;
    STRESS_ASSERT(j1939_init(&object, &config) == 0, seed, 0U,
                  "invalid-identifier", "initialization");
    (void)printf("invalid-identifier seed=%" PRIu32 " iterations=%" PRIu64
                 "\n", seed, STRESS_ITERATIONS);

    for (iteration = 0U; iteration < STRESS_ITERATIONS; iteration++)
    {
        struct j1939_frame invalid = {
            .id = _make_id(6U, recovery_pgn, J1939_GLOBAL_ADDRESS, 0x42U),
            .ide = 1U,
            .rtr = 0U,
            .dlc = J1939_CAN_DATA_SIZE,
            .data = {0U},
        };
        struct j1939_frame recovery = {
            .id = 0U,
            .ide = 1U,
            .rtr = 0U,
            .dlc = 1U,
            .data = {0U},
        };
        uint32_t invalid_view = CPU_TO_BE32(invalid.id);
        uint8_t source =
            (uint8_t)(STRESS_RANDOM_NEXT(random_state) % J1939_NULL_ADDRESS);

        if (source == STRESS_LOCAL_ADDRESS)
        {
            source = (uint8_t)(source + 1U);
        }
        (void)U32_SET_FIELD(invalid_view, 0U, 3U,
                            (uint8_t)((STRESS_RANDOM_NEXT(random_state) % 7U) +
                                      1U));
        invalid.id = BE32_TO_CPU(invalid_view);
        STRESS_ASSERT(j1939_on_recv(&object, &invalid) == EINVAL,
                      seed, iteration, "invalid-identifier",
                      "out-of-range ID rejection");
        STRESS_ASSERT((!_callback_failed) &&
                          (_message_count == iteration) &&
                          (_send_count == 0U) && (_error_count == 0U) &&
                          (object.pool[0].owner == STRESS_BUFFER_IDLE),
                      seed, iteration, "invalid-identifier",
                      "rejection side effects");

        recovery.id = _make_id(6U, recovery_pgn,
                               J1939_GLOBAL_ADDRESS, source);
        recovery.data[0] = (uint8_t)STRESS_RANDOM_NEXT(random_state);
        _expected_message.pgn = recovery_pgn;
        _expected_message.priority = 6U;
        _expected_message.source_address = source;
        _expected_message.destination_address = J1939_GLOBAL_ADDRESS;
        _expected_message.length = 1U;
        _expected_message.data[0] = recovery.data[0];
        _message_expected = true;
        STRESS_ASSERT(j1939_on_recv(&object, &recovery) == 0,
                      seed, iteration, "invalid-identifier",
                      "post-rejection recovery return");
        _message_expected = false;
        STRESS_ASSERT((!_callback_failed) &&
                          (_message_count == (iteration + 1U)),
                      seed, iteration, "invalid-identifier",
                      "post-rejection recovery delivery");
    }

    return true;
}

/// @brief 执行十亿次畸形 TP 异常检测与恢复循环。
/// @return 每一次注入的异常都被检出且恢复成功时返回 true。
static bool _stress_protocol_anomalies(void)
{
    const uint32_t seed = UINT32_C(0x4A193903);
    uint32_t random_state = seed;
    struct j1939 object;
    const struct j1939_config config = {
        .addr = STRESS_LOCAL_ADDRESS,
        .on_send = _on_send,
        .on_message = _on_message,
        .on_error = _on_error,
    };
    const uint32_t transported_pgn = UINT32_C(0x00FE00);
    uint64_t injected = 0U;
    uint64_t detected = 0U;
    uint64_t iteration;

    _send_count = 0U;
    _message_count = 0U;
    _error_count = 0U;
    _callback_failed = false;
    _message_expected = false;
    STRESS_ASSERT(j1939_init(&object, &config) == 0, seed, 0U,
                  "protocol-anomaly", "initialization");
    (void)printf("protocol-anomaly seed=%" PRIu32 " iterations=%" PRIu64
                 "\n", seed, STRESS_ITERATIONS);

    for (iteration = 0U; iteration < STRESS_ITERATIONS; iteration++)
    {
        _Alignas(uint32_t) union stress_tp_cm_view cm = {
            .start = {
                .control = STRESS_TP_CM_RTS,
                .length = CPU_TO_LE16(9U),
                .packet_count = 2U,
                .max_block_size = 2U,
                .pgn = {
                    .low = CPU_TO_LE16((uint16_t)transported_pgn),
                    .page = 0U,
                },
            },
        };
        struct j1939_frame anomaly = {
            .id = 0U,
            .ide = 1U,
            .rtr = 0U,
            .dlc = J1939_CAN_DATA_SIZE,
            .data = {0U},
        };
        struct j1939_frame recovery = {
            .id = 0U,
            .ide = 1U,
            .rtr = 0U,
            .dlc = 1U,
            .data = {0U},
        };
        const uint64_t sends_before = _send_count;
        const uint64_t errors_before = _error_count;
        uint8_t source =
            (uint8_t)(STRESS_RANDOM_NEXT(random_state) % J1939_NULL_ADDRESS);
        const uint8_t anomaly_kind = (uint8_t)(iteration % 4U);
        uint64_t expected_send_delta = 0U;
        uint64_t expected_error_delta = 0U;

        if (source == STRESS_LOCAL_ADDRESS)
        {
            source = (uint8_t)(source + 1U);
        }
        anomaly.id = _make_id(7U, J1939_PGN_TP_CM,
                              STRESS_LOCAL_ADDRESS, source);
        if (anomaly_kind == 0U)
        {
            anomaly.dlc = J1939_CAN_DATA_SIZE - 1U;
        }
        else if (anomaly_kind == 1U)
        {
            (void)U8_SET_FIELD(cm.start.pgn.page, 0U, 6U, 1U);
        }
        else if (anomaly_kind == 2U)
        {
            cm.start.control = STRESS_TP_CM_BAM;
            cm.start.max_block_size = 0U;
            anomaly.id = _make_id(7U, J1939_PGN_TP_CM,
                                  J1939_GLOBAL_ADDRESS, source);
            expected_error_delta = 1U;
        }
        else
        {
            cm.start.packet_count = 3U;
            expected_send_delta = 1U;
            expected_error_delta = 1U;
        }
        (void)memcpy(anomaly.data, cm.bytes, sizeof(anomaly.data));
        injected++;
        STRESS_ASSERT(j1939_on_recv(&object, &anomaly) == 0,
                      seed, iteration, "protocol-anomaly",
                      "documented reject return");
        if ((!_callback_failed) &&
            (_send_count == (sends_before + expected_send_delta)) &&
            (_error_count == (errors_before + expected_error_delta)) &&
            (_message_count == iteration) &&
            (object.pool[0].owner == STRESS_BUFFER_IDLE))
        {
            detected++;
        }
        STRESS_ASSERT(detected == injected, seed, iteration,
                      "protocol-anomaly", "injected equals detected");

        recovery.id = _make_id(6U, transported_pgn,
                               J1939_GLOBAL_ADDRESS, source);
        recovery.data[0] = (uint8_t)STRESS_RANDOM_NEXT(random_state);
        _expected_message.pgn = transported_pgn;
        _expected_message.priority = 6U;
        _expected_message.source_address = source;
        _expected_message.destination_address = J1939_GLOBAL_ADDRESS;
        _expected_message.length = 1U;
        _expected_message.data[0] = recovery.data[0];
        _message_expected = true;
        STRESS_ASSERT(j1939_on_recv(&object, &recovery) == 0,
                      seed, iteration, "protocol-anomaly",
                      "post-anomaly recovery return");
        _message_expected = false;
        STRESS_ASSERT((!_callback_failed) &&
                          (_message_count == (iteration + 1U)),
                      seed, iteration, "protocol-anomaly",
                      "post-anomaly recovery delivery");
    }

    STRESS_ASSERT((injected == STRESS_ITERATIONS) &&
                      (detected == injected),
                  seed, STRESS_ITERATIONS, "protocol-anomaly",
                  "final injected and detected totals");
    return true;
}

/// @brief 执行十亿次完整的随机化双分组 BAM 接收循环。
/// @return 每次传输都收敛到一个空闲会话时返回 true。
static bool _stress_multiframe_convergence(void)
{
    const uint32_t seed = UINT32_C(0x4A193904);
    uint32_t random_state = seed;
    struct j1939 object;
    const struct j1939_config config = {
        .addr = STRESS_LOCAL_ADDRESS,
        .on_send = _on_send,
        .on_message = _on_message,
        .on_error = _on_error,
    };
    const uint32_t transported_pgn = UINT32_C(0x00FE00);
    uint64_t iteration;

    _send_count = 0U;
    _message_count = 0U;
    _error_count = 0U;
    _callback_failed = false;
    _message_expected = false;
    STRESS_ASSERT(j1939_init(&object, &config) == 0, seed, 0U,
                  "multiframe-convergence", "initialization");
    (void)printf("multiframe-convergence seed=%" PRIu32
                 " iterations=%" PRIu64 "\n", seed, STRESS_ITERATIONS);

    for (iteration = 0U; iteration < STRESS_ITERATIONS; iteration++)
    {
        const _Alignas(uint32_t) union stress_tp_cm_view cm = {
            .start = {
                .control = STRESS_TP_CM_BAM,
                .length = CPU_TO_LE16(9U),
                .packet_count = 2U,
                .max_block_size = 0xFFU,
                .pgn = {
                    .low = CPU_TO_LE16((uint16_t)transported_pgn),
                    .page = 0U,
                },
            },
        };
        const _Alignas(uint32_t) union stress_tp_dt_view dt1 = {
            .packet = {
                .sequence = 1U,
                .payload = {1U, 2U, 3U, 4U, 5U, 6U, 7U},
            },
        };
        const _Alignas(uint32_t) union stress_tp_dt_view dt2 = {
            .packet = {
                .sequence = 2U,
                .payload = {8U, 9U, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU},
            },
        };
        struct j1939_frame frame = {
            .id = 0U,
            .ide = 1U,
            .rtr = 0U,
            .dlc = J1939_CAN_DATA_SIZE,
            .data = {0U},
        };
        uint8_t source =
            (uint8_t)(STRESS_RANDOM_NEXT(random_state) % J1939_NULL_ADDRESS);
        const uint8_t priority =
            (uint8_t)(STRESS_RANDOM_NEXT(random_state) % 8U);

        if (source == STRESS_LOCAL_ADDRESS)
        {
            source = (uint8_t)(source + 1U);
        }
        frame.id = _make_id(priority, J1939_PGN_TP_CM,
                            J1939_GLOBAL_ADDRESS, source);
        (void)memcpy(frame.data, cm.bytes, sizeof(frame.data));
        STRESS_ASSERT(j1939_on_recv(&object, &frame) == 0,
                      seed, iteration, "multiframe-convergence",
                      "BAM start");
        frame.id = _make_id(priority, J1939_PGN_TP_DT,
                            J1939_GLOBAL_ADDRESS, source);
        (void)memcpy(frame.data, dt1.bytes, sizeof(frame.data));
        STRESS_ASSERT(j1939_on_recv(&object, &frame) == 0,
                      seed, iteration, "multiframe-convergence",
                      "first TP.DT");

        _expected_message.pgn = transported_pgn;
        _expected_message.priority = priority;
        _expected_message.source_address = source;
        _expected_message.destination_address = J1939_GLOBAL_ADDRESS;
        _expected_message.length = 9U;
        (void)memcpy(_expected_message.data, dt1.packet.payload,
                     sizeof(dt1.packet.payload));
        (void)memcpy(&_expected_message.data[7], dt2.packet.payload, 2U);
        _message_expected = true;
        (void)memcpy(frame.data, dt2.bytes, sizeof(frame.data));
        STRESS_ASSERT(j1939_on_recv(&object, &frame) == 0,
                      seed, iteration, "multiframe-convergence",
                      "final TP.DT");
        _message_expected = false;
        STRESS_ASSERT((!_callback_failed) &&
                          (_message_count == (iteration + 1U)) &&
                          (_send_count == 0U) && (_error_count == 0U) &&
                          (object.pool[0].owner == STRESS_BUFFER_IDLE),
                      seed, iteration, "multiframe-convergence",
                      "complete delivery and cleanup");
    }

    return true;
}

/// @brief 执行十亿次定向启动、中止、超时与复用循环。
/// @return 每个完成的循环都释放其唯一的池槽位时返回 true。
static bool _stress_resource_cleanup(void)
{
    const uint32_t seed = UINT32_C(0x4A193905);
    uint32_t random_state = seed;
    struct j1939 object;
    const struct j1939_config config = {
        .addr = STRESS_LOCAL_ADDRESS,
        .on_send = _on_send,
        .on_message = _on_message,
        .on_error = _on_error,
    };
    const uint32_t transported_pgn = UINT32_C(0x00EF00);
    uint64_t iteration;

    _send_count = 0U;
    _message_count = 0U;
    _error_count = 0U;
    _callback_failed = false;
    _message_expected = false;
    STRESS_ASSERT(j1939_init(&object, &config) == 0, seed, 0U,
                  "resource-cleanup", "initialization");
    (void)printf("resource-cleanup seed=%" PRIu32 " iterations=%" PRIu64
                 "\n", seed, STRESS_ITERATIONS);

    for (iteration = 0U; iteration < STRESS_ITERATIONS; iteration++)
    {
        const _Alignas(uint32_t) union stress_tp_cm_view rts = {
            .start = {
                .control = STRESS_TP_CM_RTS,
                .length = CPU_TO_LE16(9U),
                .packet_count = 2U,
                .max_block_size = 2U,
                .pgn = {
                    .low = CPU_TO_LE16((uint16_t)transported_pgn),
                    .page = 0U,
                },
            },
        };
        const _Alignas(uint32_t) union stress_tp_cm_view abort = {
            .abort = {
                .control = STRESS_TP_CM_ABORT,
                .reason = 3U,
                .reserved = {0xFFU, 0xFFU, 0xFFU},
                .pgn = {
                    .low = CPU_TO_LE16((uint16_t)transported_pgn),
                    .page = 0U,
                },
            },
        };
        struct j1939_frame frame = {
            .id = 0U,
            .ide = 1U,
            .rtr = 0U,
            .dlc = J1939_CAN_DATA_SIZE,
            .data = {0U},
        };
        struct j1939_frame recovery = {
            .id = 0U,
            .ide = 1U,
            .rtr = 0U,
            .dlc = 1U,
            .data = {0U},
        };
        uint8_t source =
            (uint8_t)(STRESS_RANDOM_NEXT(random_state) % J1939_NULL_ADDRESS);

        if (source == STRESS_LOCAL_ADDRESS)
        {
            source = (uint8_t)(source + 1U);
        }
        frame.id = _make_id(7U, J1939_PGN_TP_CM,
                            STRESS_LOCAL_ADDRESS, source);
        (void)memcpy(frame.data, rts.bytes, sizeof(frame.data));
        STRESS_ASSERT(j1939_on_recv(&object, &frame) == 0,
                      seed, iteration, "resource-cleanup", "RTS start");
        STRESS_ASSERT((object.pool[0].owner != STRESS_BUFFER_IDLE) &&
                          (_send_count == (iteration + 1U +
                                          ((iteration + 1U) / 2U))),
                      seed, iteration, "resource-cleanup",
                      "session allocated and CTS sent");

        if ((iteration % 2U) == 0U)
        {
            STRESS_ASSERT(j1939_on_step(&object, STRESS_T2_TIMEOUT_US) == 0,
                          seed, iteration, "resource-cleanup",
                          "timeout cleanup return");
        }
        else
        {
            frame.id = _make_id(7U, J1939_PGN_TP_CM,
                                STRESS_LOCAL_ADDRESS, source);
            (void)memcpy(frame.data, abort.bytes, sizeof(frame.data));
            STRESS_ASSERT(j1939_on_recv(&object, &frame) == 0,
                          seed, iteration, "resource-cleanup",
                          "peer abort cleanup return");
        }
        STRESS_ASSERT((!_callback_failed) &&
                          (object.pool[0].owner == STRESS_BUFFER_IDLE) &&
                          (_error_count == (iteration + 1U)),
                      seed, iteration, "resource-cleanup",
                      "slot and failure cleanup");

        recovery.id = _make_id(6U, UINT32_C(0x00FE00),
                               J1939_GLOBAL_ADDRESS, source);
        recovery.data[0] = (uint8_t)STRESS_RANDOM_NEXT(random_state);
        _expected_message.pgn = UINT32_C(0x00FE00);
        _expected_message.priority = 6U;
        _expected_message.source_address = source;
        _expected_message.destination_address = J1939_GLOBAL_ADDRESS;
        _expected_message.length = 1U;
        _expected_message.data[0] = recovery.data[0];
        _message_expected = true;
        STRESS_ASSERT(j1939_on_recv(&object, &recovery) == 0,
                      seed, iteration, "resource-cleanup",
                      "post-cleanup recovery return");
        _message_expected = false;
        STRESS_ASSERT((!_callback_failed) &&
                          (_message_count == (iteration + 1U)),
                      seed, iteration, "resource-cleanup",
                      "post-cleanup recovery delivery");
    }

    return true;
}

/// @brief 执行十亿次全宽随机化定时器节拍。
/// @return 每个节拍之后空闲实例仍可使用时返回 true。
static bool _stress_random_timer_ticks(void)
{
    const uint32_t seed = UINT32_C(0x4A193906);
    uint32_t random_state = seed;
    struct j1939 object;
    const struct j1939_config config = {
        .addr = STRESS_LOCAL_ADDRESS,
        .on_send = _on_send,
        .on_message = _on_message,
        .on_error = _on_error,
    };
    uint64_t iteration;

    _send_count = 0U;
    _message_count = 0U;
    _error_count = 0U;
    _callback_failed = false;
    _message_expected = false;
    STRESS_ASSERT(j1939_init(&object, &config) == 0, seed, 0U,
                  "random-timer-tick", "initialization");
    (void)printf("random-timer-tick seed=%" PRIu32 " iterations=%" PRIu64
                 "\n", seed, STRESS_ITERATIONS);

    for (iteration = 0U; iteration < STRESS_ITERATIONS; iteration++)
    {
        uint32_t elapsed_us;

        if (iteration == 0U)
        {
            elapsed_us = 0U;
        }
        else if (iteration == 1U)
        {
            elapsed_us = UINT32_MAX;
        }
        else
        {
            elapsed_us = STRESS_RANDOM_NEXT(random_state);
        }
        STRESS_ASSERT(j1939_on_step(&object, elapsed_us) == 0,
                      seed, iteration, "random-timer-tick", "timer return");
        STRESS_ASSERT((!_callback_failed) && (_send_count == 0U) &&
                          (_message_count == 0U) && (_error_count == 0U) &&
                          (object.pool[0].owner == STRESS_BUFFER_IDLE),
                      seed, iteration, "random-timer-tick",
                      "idle timer state");
    }

    {
        const uint8_t payload = 0x5AU;
        const struct j1939_frame recovery = {
            .id = _make_id(6U, UINT32_C(0x00FE00),
                           J1939_GLOBAL_ADDRESS, 0x42U),
            .ide = 1U,
            .rtr = 0U,
            .dlc = 1U,
            .data = {payload},
        };

        _expected_message.pgn = UINT32_C(0x00FE00);
        _expected_message.priority = 6U;
        _expected_message.source_address = 0x42U;
        _expected_message.destination_address = J1939_GLOBAL_ADDRESS;
        _expected_message.length = 1U;
        _expected_message.data[0] = payload;
        _message_expected = true;
        STRESS_ASSERT(j1939_on_recv(&object, &recovery) == 0,
                      seed, STRESS_ITERATIONS, "random-timer-tick",
                      "post-timer recovery return");
        _message_expected = false;
        STRESS_ASSERT((!_callback_failed) && (_message_count == 1U),
                      seed, STRESS_ITERATIONS, "random-timer-tick",
                      "post-timer recovery delivery");
    }

    return true;
}

/// @brief 执行全部必需的 J1939 十亿次迭代压力测试战役。
/// @return 所有战役通过时返回 0，否则返回 1。
int main(void)
{
    if (!_stress_valid_random_frames() ||
        !_stress_invalid_identifiers() ||
        !_stress_protocol_anomalies() ||
        !_stress_multiframe_convergence() ||
        !_stress_resource_cleanup() ||
        !_stress_random_timer_ticks())
    {
        return 1;
    }

    (void)printf("PASS: all J1939 billion-iteration stress campaigns\n");
    return 0;
}
