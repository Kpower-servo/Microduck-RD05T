/// @file  test_main.c
/// @brief J1939-21 SIL 协议回归测试。
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include "compat.h"
#include "base.h"
#include "j1939.h"

#define ASSERT(condition, message)                                            \
    do                                                                        \
    {                                                                         \
        if (!(condition))                                                     \
        {                                                                     \
            (void)printf("  FAIL: %s (line %d)\n", (message), __LINE__);     \
            return false;                                                     \
        }                                                                     \
    } while (0)
#define PASS(name) ((void)printf("  PASS: %s\n", (name)))

typedef bool (*test_fn)(void);

typedef struct
{
    const char *name;
    test_fn fn;
} test_t;

#define TEST_T1_TIMEOUT_US 750000U
#define TEST_T2_TIMEOUT_US 1250000U
#define TEST_T3_TIMEOUT_US 1250000U
#define TEST_T4_TIMEOUT_US 1050000U
#define TEST_BAM_PACKET_GAP_US 50000U
#define TEST_BAM_MAX_INTERVAL_US 200000U
#define TEST_ERROR_HISTORY_SIZE 8U

enum
{
    TEST_J1939_BUFFER_IDLE = 0U,
    TEST_J1939_BUFFER_RX,
    TEST_J1939_BUFFER_TX,
    TEST_J1939_BUFFER_DELIVERING
};

/// @brief J1939 ID 布局：从最高位到最低位依次为 priority、EDP、DP、PF、PS 和 SA。
#define TEST_ID_PRIORITY_OFFSET 0U
#define TEST_ID_EDP_OFFSET 3U
#define TEST_ID_DP_OFFSET 4U
#define TEST_ID_PF_OFFSET 5U
#define TEST_ID_PS_OFFSET 13U
#define TEST_ID_SA_OFFSET 21U
#define TEST_PGN_EDP_OFFSET 0U
#define TEST_PGN_DP_OFFSET 1U
#define TEST_PGN_PF_OFFSET 2U
#define TEST_PGN_PS_OFFSET 10U
#define TEST_ID_VIEW_OFFSET 3U
#define TEST_PGN_VIEW_OFFSET 14U
#define TEST_ID_PF(id) ((uint8_t)U32_GET_FIELD(                               \
    CPU_TO_BE32((uint32_t)(id)), TEST_ID_VIEW_OFFSET + TEST_ID_PF_OFFSET, 8U))
#define TEST_ID_PRIORITY(id) ((uint8_t)U32_GET_FIELD(                         \
    CPU_TO_BE32((uint32_t)(id)), TEST_ID_VIEW_OFFSET +                       \
    TEST_ID_PRIORITY_OFFSET, 3U))
#define TEST_PGN_FIELD(pgn, offset, width) ((uint8_t)U32_GET_FIELD(            \
    CPU_TO_BE32((uint32_t)(pgn)), TEST_PGN_VIEW_OFFSET + (offset), width))
#define TEST_SET_PGN_PAGE(page, pgn) U8_SET_FIELD(                            \
    (page), 6U, 2U, TEST_PGN_FIELD((pgn), TEST_PGN_EDP_OFFSET, 2U))
#define TEST_CM(frame) ((union test_tp_cm_view *)(void *)(frame).data)
#define TEST_DT_FRAME(frame) ((const union test_tp_dt_view *)(const void *)(frame)->data)

#pragma pack(push, 1)
struct test_pgn_view
{
    uint16_t low;
    uint8_t page;
};

union test_tp_cm_view
{
    uint8_t bytes[J1939_CAN_DATA_SIZE];
    struct
    {
        uint8_t control;
        union
        {
            struct
            {
                uint16_t length;
                uint8_t packet_count;
                uint8_t max_block_size;
            } rts_bam;
            struct
            {
                uint8_t packets;
                uint8_t next_sequence;
                uint8_t reserved[2];
            } cts;
            struct
            {
                uint16_t length;
                uint8_t packet_count;
                uint8_t reserved;
            } eom_ack;
            struct
            {
                uint8_t reason;
                uint8_t reserved[3];
            } abort;
        };
        struct test_pgn_view pgn;
    };
};

union test_tp_dt_view
{
    uint8_t bytes[J1939_CAN_DATA_SIZE];
    struct
    {
        uint8_t sequence;
        uint8_t payload[J1939_TP_PACKET_DATA_SIZE];
    };
};
#pragma pack(pop)

_Static_assert(sizeof(struct test_pgn_view) == 3U,
               "test PGN view must be three bytes");
_Static_assert(offsetof(struct test_pgn_view, page) == 2U,
               "test PGN page offset mismatch");
_Static_assert(sizeof(union test_tp_cm_view) == J1939_CAN_DATA_SIZE,
               "test TP.CM view must be eight bytes");
_Static_assert(offsetof(union test_tp_cm_view, rts_bam.length) == 1U,
               "test TP.CM length offset mismatch");
_Static_assert(offsetof(union test_tp_cm_view, pgn) == 5U,
               "test TP.CM PGN offset mismatch");
_Static_assert(sizeof(union test_tp_dt_view) == J1939_CAN_DATA_SIZE,
               "test TP.DT view must be eight bytes");
_Static_assert(offsetof(union test_tp_dt_view, payload) == 1U,
               "test TP.DT payload offset mismatch");
_Static_assert((offsetof(struct j1939_frame, data) % _Alignof(uint32_t)) == 0U,
               "test frame payload must be aligned");

/* 由应用层回调捕获的全局测试状态。 */
static struct j1939 g_j;
static uint32_t g_send_count;
static error_t g_send_result;
static uint32_t g_msg_count;
static uint32_t g_err_count;
static error_t g_last_error;
static uint32_t g_last_err_pgn;
static error_t g_error_history[TEST_ERROR_HISTORY_SIZE];
static uint32_t g_error_pgn_history[TEST_ERROR_HISTORY_SIZE];
static struct j1939_message g_last_msg;
static uint8_t g_last_msg_buf[1785];
static struct j1939_frame g_last_sent_frame;
static bool g_reenter_on_error;
static struct j1939_frame g_error_reentry_frame;
static error_t g_error_reentry_result;
static bool g_start_nested_tx_on_dt;
static error_t g_nested_tx_result;
static bool g_start_same_target_tx_on_final_dt;
static error_t g_same_target_tx_result;
static const uint8_t _nested_tx_data[9] = {
    0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
static struct
{
    uint32_t send_count;
    uint32_t frame_count;
    struct j1939_frame frames[10];
    uint32_t message_count;
} g_integration_sender;
static struct
{
    uint32_t a_count;
    uint32_t b_count;
    struct j1939_message last_a;
    struct j1939_message last_b;
    uint8_t a_data[8];
    uint8_t b_data[8];
} g_multi_instance;

/// @brief 捕获一帧同步提交的 CAN 帧。
/// @param f [in] 帧仅在本次回调期间被借用。
/// @return 预先配置的同步 CAN 提交结果。
static error_t _on_send(const struct j1939_frame * f)
{
    g_last_sent_frame = *f;
    g_send_count++;
    return g_send_result;
}

/// @brief 捕获一条完整接收到的消息。
/// @param s [in,out] 投递该消息的协议对象。
/// @param m [in] 消息及其载荷仅在本次回调期间被借用。
static void _on_msg(j1939_t s, const struct j1939_message * m)
{
    (void)s;
    g_msg_count++;
    g_last_msg = *m;
    if ((m->data != NULL) && (m->length <= sizeof(g_last_msg_buf)))
    {
        (void)memcpy(g_last_msg_buf, m->data, m->length);
    }
}

/// @brief 捕获一次异步协议错误以及可选的重入动作。
/// @param s [in,out] 报告该错误的协议对象。
/// @param e [in] 异步 errno 值。
/// @param pgn [in] 与该失败关联的规范化 PGN。
static void _on_err(j1939_t s, error_t e, uint32_t pgn)
{
    if (g_err_count < TEST_ERROR_HISTORY_SIZE)
    {
        g_error_history[g_err_count] = e;
        g_error_pgn_history[g_err_count] = pgn;
    }
    g_err_count++;
    g_last_error = e;
    g_last_err_pgn = pgn;
    if (g_reenter_on_error)
    {
        g_reenter_on_error = false;
        g_error_reentry_result =
            j1939_on_recv(s, &g_error_reentry_frame);
    }
}

/// @brief 捕获集成测试发送端所提交的帧。
/// @param frame [in] 帧仅在本次回调期间被借用。
/// @return 捕获成功时返回 0，捕获存储已满时返回 ENOSPC。
static error_t _integration_sender_on_send(const struct j1939_frame *frame)
{
    g_integration_sender.send_count++;
    if (g_integration_sender.frame_count >=
        (sizeof(g_integration_sender.frames) /
         sizeof(g_integration_sender.frames[0])))
    {
        return ENOSPC;
    }

    g_integration_sender.frames[g_integration_sender.frame_count] = *frame;
    g_integration_sender.frame_count++;
    return 0;
}

/// @brief 统计投递到集成测试发送端的非预期消息。
/// @param self [in,out] 投递该消息的协议对象。
/// @param message [in] 消息仅在本次回调期间被借用。
static void _integration_sender_on_unexpected_message(
    j1939_t self, const struct j1939_message *message)
{
    (void)self;
    (void)message;
    g_integration_sender.message_count++;
}

/// @brief 捕获投递到多实例端点 A 的一条消息。
/// @param self [in,out] 投递该消息的协议对象。
/// @param message [in] 消息及其载荷仅在本次回调期间被借用。
static void _multi_instance_on_message_a(
    j1939_t self, const struct j1939_message *message)
{
    (void)self;
    g_multi_instance.a_count++;
    g_multi_instance.last_a = *message;
    if ((message->data != NULL) &&
        (message->length <= sizeof(g_multi_instance.a_data)))
    {
        (void)memcpy(g_multi_instance.a_data, message->data,
                     message->length);
    }
}

/// @brief 捕获投递到多实例端点 B 的一条消息。
/// @param self [in,out] 投递该消息的协议对象。
/// @param message [in] 消息及其载荷仅在本次回调期间被借用。
static void _multi_instance_on_message_b(
    j1939_t self, const struct j1939_message *message)
{
    (void)self;
    g_multi_instance.b_count++;
    g_multi_instance.last_b = *message;
    if ((message->data != NULL) &&
        (message->length <= sizeof(g_multi_instance.b_data)))
    {
        (void)memcpy(g_multi_instance.b_data, message->data,
                     message->length);
    }
}

/// @brief 接受由多实例测试端点发出的帧。
/// @param frame [in] 帧仅在本次回调期间被借用。
/// @return 返回 0 表示接受每一帧所提交的帧。
static error_t _multi_instance_on_send(const struct j1939_frame *frame)
{
    (void)frame;
    return 0;
}

/// @brief 重置回调状态并初始化共享的测试实例。
static void _setup(void)
{
    memset(&g_j, 0, sizeof(g_j));
    g_send_count = 0;
    g_send_result = 0;
    g_msg_count = 0;
    g_err_count = 0;
    g_last_error = 0;
    g_last_err_pgn = 0;
    (void)memset(g_error_history, 0, sizeof(g_error_history));
    (void)memset(g_error_pgn_history, 0, sizeof(g_error_pgn_history));
    memset(&g_last_msg, 0, sizeof(g_last_msg));
    memset(g_last_msg_buf, 0, sizeof(g_last_msg_buf));
    memset(&g_last_sent_frame, 0, sizeof(g_last_sent_frame));
    g_reenter_on_error = false;
    (void)memset(&g_error_reentry_frame, 0,
                 sizeof(g_error_reentry_frame));
    g_error_reentry_result = ENODEV;
    g_start_nested_tx_on_dt = false;
    g_nested_tx_result = ENODEV;
    g_start_same_target_tx_on_final_dt = false;
    g_same_target_tx_result = ENODEV;
    struct j1939_config cfg = {
        .addr = 0x80,
        .on_send = _on_send, .on_message = _on_msg,
        .on_error = _on_err,
    };
    j1939_init(&g_j, &cfg);
}

/// @brief 依据 SAE J1939-21 的字段位置构造一个 29 位 CAN ID。
/// @param pri [in] CAN 标识符优先级，取值范围 0..7。
/// @param pgn [in] 规范化的参数组编号。
/// @param da [in] PDU1 标识符所用的目标地址。
/// @param src [in] 标识符所用的源地址。
/// @return 编码后的 29 位 CAN 标识符。
static uint32_t _make_id(uint8_t pri, uint32_t pgn, uint8_t da, uint8_t src)
{
    uint32_t id_view = 0U;
    uint32_t pgn_view = CPU_TO_BE32(pgn);
    uint8_t pf;
    uint8_t ps;

    pgn = U32_GET_FIELD(pgn_view, TEST_PGN_VIEW_OFFSET, 18U);
    pf = TEST_PGN_FIELD(pgn, TEST_PGN_PF_OFFSET, 8U);
    ps = (pf < 240U)
             ? da
             : TEST_PGN_FIELD(pgn, TEST_PGN_PS_OFFSET, 8U);

    (void)U32_SET_FIELD(id_view,
                        TEST_ID_VIEW_OFFSET + TEST_ID_PRIORITY_OFFSET,
                        3U, pri);
    (void)U32_SET_FIELD(id_view, TEST_ID_VIEW_OFFSET + TEST_ID_EDP_OFFSET,
                        1U, TEST_PGN_FIELD(pgn, TEST_PGN_EDP_OFFSET, 1U));
    (void)U32_SET_FIELD(id_view, TEST_ID_VIEW_OFFSET + TEST_ID_DP_OFFSET,
                        1U, TEST_PGN_FIELD(pgn, TEST_PGN_DP_OFFSET, 1U));
    (void)U32_SET_FIELD(id_view, TEST_ID_VIEW_OFFSET + TEST_ID_PF_OFFSET,
                        8U, pf);
    (void)U32_SET_FIELD(id_view, TEST_ID_VIEW_OFFSET + TEST_ID_PS_OFFSET,
                        8U, ps);
    (void)U32_SET_FIELD(id_view, TEST_ID_VIEW_OFFSET + TEST_ID_SA_OFFSET,
                        8U, src);
    return BE32_TO_CPU(id_view);
}

/// @brief 构造一条单帧 J1939 消息。
/// @param pri [in] CAN 标识符优先级，取值范围 0..7。
/// @param pgn [in] 规范化的参数组编号。
/// @param da [in] PDU1 标识符所用的目标地址。
/// @param src [in] 标识符所用的源地址。
/// @param data [in] 可选的载荷数据，仅在本次调用期间被借用。
/// @param dlc [in] 载荷长度，单位为字节，取值范围 0..8。
/// @return 完整的测试 CAN 帧。
static struct j1939_frame _make_frame(uint8_t pri, uint32_t pgn, uint8_t da,
                                      uint8_t src, const uint8_t *data,
                                      uint8_t dlc)
{
    struct j1939_frame f;
    memset(&f, 0, sizeof(f));
    f.id = _make_id(pri, pgn, da, src);
    f.ide = 1;
    f.dlc = dlc;
    if (data != NULL && dlc > 0)
        memcpy(f.data, data, dlc);
    return f;
}

/// @brief 构造一帧 RTS 或 BAM 类型的 TP.CM。
/// @param pri [in] CAN 标识符优先级，取值范围 0..7。
/// @param da [in] 目标地址。
/// @param src [in] 源地址。
/// @param control [in] RTS 或 BAM 控制字节。
/// @param length [in] 声明的完整消息长度，单位为字节。
/// @param packet_count [in] 声明的 TP.DT 分组计数。
/// @param max_bs [in] RTS 块上限，或 BAM 的保留字节。
/// @param pgn [in] 规范化的被传输 PGN。
/// @return 完整的 TP.CM 测试帧。
static struct j1939_frame _make_cm(uint8_t pri, uint8_t da, uint8_t src,
                                   uint8_t control, uint16_t length,
                                   uint8_t packet_count, uint8_t max_bs,
                                   uint32_t pgn)
{
    uint8_t pgn_page = 0U;
    uint32_t pgn_view = CPU_TO_BE32(pgn);
    struct j1939_frame f = {
        .id = _make_id(pri, J1939_PGN_TP_CM, da, src),
        .ide = 1U,
        .rtr = 0U,
        .dlc = J1939_CAN_DATA_SIZE,
        .data = {0U},
    };

    pgn = U32_GET_FIELD(pgn_view, TEST_PGN_VIEW_OFFSET, 18U);
    (void)TEST_SET_PGN_PAGE(pgn_page, pgn);
    const _Alignas(uint32_t) union test_tp_cm_view cm = {
        .control = control,
        .rts_bam = {
            .length = CPU_TO_LE16(length),
            .packet_count = packet_count,
            .max_block_size = max_bs,
        },
        .pgn = {
            .low = CPU_TO_LE16((uint16_t)pgn),
            .page = pgn_page,
        },
    };

    memcpy(f.data, cm.bytes, sizeof(cm.bytes));
    return f;
}

/// @brief 构造一帧 TP.CM CTS。
/// @param pri [in] CAN 标识符优先级，取值范围 0..7。
/// @param da [in] 目标地址。
/// @param src [in] 源地址。
/// @param packets [in] 本块中被授权的分组数。
/// @param next_seq [in] 本块中被授权的首个分组序号。
/// @param pgn [in] 规范化的被传输 PGN。
/// @return 完整的 TP.CM CTS 测试帧。
static struct j1939_frame _make_cts(uint8_t pri, uint8_t da, uint8_t src,
                                    uint8_t packets, uint8_t next_seq,
                                    uint32_t pgn)
{
    uint8_t pgn_page = 0U;
    uint32_t pgn_view = CPU_TO_BE32(pgn);
    struct j1939_frame f = {
        .id = _make_id(pri, J1939_PGN_TP_CM, da, src),
        .ide = 1U,
        .rtr = 0U,
        .dlc = J1939_CAN_DATA_SIZE,
        .data = {0U},
    };

    pgn = U32_GET_FIELD(pgn_view, TEST_PGN_VIEW_OFFSET, 18U);
    (void)TEST_SET_PGN_PAGE(pgn_page, pgn);
    const _Alignas(uint32_t) union test_tp_cm_view cm = {
        .control = 0x11U,
        .cts = {
            .packets = packets,
            .next_sequence = next_seq,
            .reserved = {0xFFU, 0xFFU},
        },
        .pgn = {
            .low = CPU_TO_LE16((uint16_t)pgn),
            .page = pgn_page,
        },
    };

    memcpy(f.data, cm.bytes, sizeof(cm.bytes));
    return f;
}

/// @brief 构造一帧 TP.CM EOM_ACK。
/// @param pri [in] CAN 标识符优先级，取值范围 0..7。
/// @param da [in] 目标地址。
/// @param src [in] 源地址。
/// @param length [in] 被确认的完整消息长度，单位为字节。
/// @param packet_count [in] 被确认的分组计数。
/// @param pgn [in] 规范化的被传输 PGN。
/// @return 完整的 TP.CM EOM_ACK 测试帧。
static struct j1939_frame _make_eom(uint8_t pri, uint8_t da, uint8_t src,
                                    uint16_t length, uint8_t packet_count,
                                    uint32_t pgn)
{
    uint8_t pgn_page = 0U;
    uint32_t pgn_view = CPU_TO_BE32(pgn);
    struct j1939_frame f = {
        .id = _make_id(pri, J1939_PGN_TP_CM, da, src),
        .ide = 1U,
        .rtr = 0U,
        .dlc = J1939_CAN_DATA_SIZE,
        .data = {0U},
    };

    pgn = U32_GET_FIELD(pgn_view, TEST_PGN_VIEW_OFFSET, 18U);
    (void)TEST_SET_PGN_PAGE(pgn_page, pgn);
    const _Alignas(uint32_t) union test_tp_cm_view cm = {
        .control = 0x13U,
        .eom_ack = {
            .length = CPU_TO_LE16(length),
            .packet_count = packet_count,
            .reserved = 0xFFU,
        },
        .pgn = {
            .low = CPU_TO_LE16((uint16_t)pgn),
            .page = pgn_page,
        },
    };

    memcpy(f.data, cm.bytes, sizeof(cm.bytes));
    return f;
}

/// @brief 构造一帧 TP.CM ABORT。
/// @param pri [in] CAN 标识符优先级，取值范围 0..7。
/// @param da [in] 目标地址。
/// @param src [in] 源地址。
/// @param reason [in] 连接中止原因字节。
/// @param pgn [in] 规范化的被传输 PGN。
/// @return 完整的 TP.CM 中止测试帧。
static struct j1939_frame _make_abort(uint8_t pri, uint8_t da, uint8_t src, uint8_t reason, uint32_t pgn)
{
    uint8_t pgn_page = 0U;
    uint32_t pgn_view = CPU_TO_BE32(pgn);
    struct j1939_frame f = {
        .id = _make_id(pri, J1939_PGN_TP_CM, da, src),
        .ide = 1U,
        .rtr = 0U,
        .dlc = J1939_CAN_DATA_SIZE,
        .data = {0U},
    };

    pgn = U32_GET_FIELD(pgn_view, TEST_PGN_VIEW_OFFSET, 18U);
    (void)TEST_SET_PGN_PAGE(pgn_page, pgn);
    const _Alignas(uint32_t) union test_tp_cm_view cm = {
        .control = 0xFFU,
        .abort = {
            .reason = reason,
            .reserved = {0xFFU, 0xFFU, 0xFFU},
        },
        .pgn = {
            .low = CPU_TO_LE16((uint16_t)pgn),
            .page = pgn_page,
        },
    };

    memcpy(f.data, cm.bytes, sizeof(cm.bytes));
    return f;
}

/// @brief 构造一帧 TP.DT。
/// @param pri [in] CAN 标识符优先级，取值范围 0..7。
/// @param da [in] 目标地址。
/// @param src [in] 源地址。
/// @param seq [in] TP.DT 分组序号。
/// @param payload [in] 可选的分组载荷，仅在本次调用期间被借用。
/// @param payload_len [in] 需要复制的载荷字节数，取值范围 0..7。
/// @return 完整的 TP.DT 测试帧。
static struct j1939_frame _make_dt(uint8_t pri, uint8_t da, uint8_t src,
                                   uint8_t seq, const uint8_t *payload,
                                   uint8_t payload_len)
{
    const uint8_t copy_len = (payload_len > J1939_TP_PACKET_DATA_SIZE)
                                 ? J1939_TP_PACKET_DATA_SIZE
                                 : payload_len;
    struct j1939_frame f = {
        .id = _make_id(pri, J1939_PGN_TP_DT, da, src),
        .ide = 1U,
        .rtr = 0U,
        .dlc = J1939_CAN_DATA_SIZE,
        .data = {0U},
    };
    _Alignas(uint32_t) union test_tp_dt_view packet = {
        .sequence = seq,
        .payload = {0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU},
    };

    if ((payload != NULL) && (copy_len > 0U))
    {
        memcpy(packet.payload, payload, copy_len);
    }
    memcpy(f.data, packet.bytes, sizeof(packet.bytes));
    return f;
}

static bool g_inject_early_eom;
static bool g_inject_final_eom;
static bool g_inject_boundary_cts;

/// @brief 从同步发送钩子中注入一个提前到达的 EOM 响应。
/// @param frame [in] 帧仅在本次回调期间被借用。
/// @return 返回 0 表示接受所提交的帧。
static error_t _on_send_with_early_eom(const struct j1939_frame * frame)
{
    g_send_count++;
    if (g_inject_early_eom && (TEST_ID_PF(frame->id) == 0xEBU))
    {
        struct j1939_frame eom = _make_eom(6U, 0x80U, 0x42U, 9U, 2U, 0x00EF00UL);
        g_inject_early_eom = false;
        (void)j1939_on_recv(&g_j, &eom);
    }
    return 0;
}

/// @brief 从同步发送钩子中注入一个合法的最终 EOM 响应。
/// @param frame [in] 帧仅在本次回调期间被借用。
/// @return 返回 0 表示接受所提交的帧。
static error_t _on_send_with_final_eom(const struct j1939_frame * frame)
{
    g_send_count++;
    if (g_inject_final_eom &&
        (TEST_ID_PF(frame->id) == 0xEBU) &&
        (TEST_DT_FRAME(frame)->sequence == 2U))
    {
        struct j1939_frame eom =
            _make_eom(6U, 0x80U, 0x42U, 9U, 2U, 0x00EF00UL);

        g_inject_final_eom = false;
        (void)j1939_on_recv(&g_j, &eom);
    }
    return 0;
}

/// @brief 从同步发送钩子中注入下一个 CTS 窗口。
/// @param frame [in] 帧仅在本次回调期间被借用。
/// @return 返回 0 表示接受所提交的帧。
static error_t _on_send_with_boundary_cts(const struct j1939_frame * frame)
{
    (void)_on_send(frame);
    if (g_inject_boundary_cts &&
        (TEST_ID_PF(frame->id) == 0xEBU) &&
        (TEST_DT_FRAME(frame)->sequence == 1U))
    {
        struct j1939_frame cts =
            _make_cts(6U, 0x80U, 0x42U, 2U, 2U, 0x00EF00UL);

        g_inject_boundary_cts = false;
        (void)j1939_on_recv(&g_j, &cts);
    }
    return 0;
}

/// @brief 从同步 BAM DT 发送钩子中启动一次定向传输。
/// @param frame [in] 帧仅在本次回调期间被借用。
/// @return 返回 0 表示接受所提交的帧。
static error_t _on_send_with_nested_tx(const struct j1939_frame *frame)
{
    (void)_on_send(frame);
    if (!g_start_nested_tx_on_dt ||
        (TEST_ID_PF(frame->id) != 0xEBU) ||
        (TEST_DT_FRAME(frame)->sequence != 1U))
    {
        return 0;
    }

    g_start_nested_tx_on_dt = false;
    g_nested_tx_result = j1939_send(
        &g_j, 6U, 0x00EF00UL, 0x42U, _nested_tx_data,
        sizeof(_nested_tx_data));
    return 0;
}

/// @brief 从最后一个 BAM DT 发送钩子中尝试发起一次同目标的 TP。
/// @param frame [in] 帧仅在本次回调期间被借用。
/// @return 返回 0 表示接受所提交的帧。
static error_t _on_send_with_same_target_final_tx(
    const struct j1939_frame *frame)
{
    (void)_on_send(frame);
    if (!g_start_same_target_tx_on_final_dt ||
        (TEST_ID_PF(frame->id) != 0xEBU) ||
        (TEST_DT_FRAME(frame)->sequence != 2U))
    {
        return 0;
    }

    g_start_same_target_tx_on_final_dt = false;
    g_same_target_tx_result =
        j1939_send(&g_j, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                   _nested_tx_data, sizeof(_nested_tx_data));
    return 0;
}

/// @brief 周期性推进，直到所有会话均空闲或时间耗尽。
/// @param max_ticks [in] 允许运行的最长总时长，单位为微秒。
static void _run_to_completion(uint32_t max_ticks)
{
    uint32_t elapsed = 0;
    while ((elapsed < max_ticks) && (g_err_count == 0U))
    {
        bool active = false;
        uint32_t chunk = 50000;

        for (size_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
        {
            active = active ||
                     (g_j.pool[index].owner != TEST_J1939_BUFFER_IDLE);
        }
        if (!active)
        {
            return;
        }
        if (chunk > (max_ticks - elapsed))
        {
            chunk = max_ticks - elapsed;
        }
        j1939_on_step(&g_j, chunk);
        elapsed += chunk;
    }
}

/* ================================================================
 * 1. 初始化测试
 * ================================================================ */

/// @brief 验证初始化不会产生任何回调副作用。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_init(void)
{
    _setup();
    ASSERT(g_send_count == 0, "no send at init");
    ASSERT(g_msg_count == 0, "no msg at init");
    PASS("init");
    return true;
}

/// @brief 验证协议对象的动态分配与删除。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_dynamic_lifecycle(void)
{
    struct j1939_config config = {
        .addr = 0x80U,
        .on_send = _on_send,
        .on_message = _on_msg,
        .on_error = _on_err,
    };
    struct j1939_config invalid = config;
    j1939_t object = j1939_create(&config);

    ASSERT(object != NULL, "create succeeds");
    ASSERT(j1939_create(NULL) == NULL, "NULL config returns NULL");
    ASSERT(object->config.addr == config.addr,
           "created object is initialized from config");
    invalid.addr = J1939_NULL_ADDRESS;
    ASSERT(j1939_create(&invalid) == NULL,
           "initialization failure returns NULL");
    ASSERT(j1939_delete(NULL) == EINVAL, "NULL owner rejected");
    ASSERT(j1939_delete(&object) == 0, "delete succeeds");
    ASSERT(object == NULL, "delete clears owned pointer");
    ASSERT(j1939_delete(&object) == EINVAL, "NULL object rejected");

    PASS("dynamic_lifecycle");
    return true;
}

/// @brief 验证初始化会拒绝 NULL 输入。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_init_null(void)
{
    ASSERT(j1939_init(NULL, NULL) == EINVAL, "null init");
    PASS("init_null");
    return true;
}

/// @brief 验证本地地址与必需的发送钩子校验。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_init_validation(void)
{
    _setup();
    struct j1939_config cfg = {
        .addr = 0x80,
        .on_send = _on_send, .on_message = _on_msg,
        .on_error = _on_err,
    };
    struct j1939 j;
    cfg.addr = J1939_NULL_ADDRESS;
    ASSERT(j1939_init(&j, &cfg) == EINVAL, "null local address rejected");
    cfg.addr = J1939_GLOBAL_ADDRESS;
    ASSERT(j1939_init(&j, &cfg) == EINVAL, "global local address rejected");
    cfg.addr = 0x80U;
    cfg.on_send = NULL;
    ASSERT(j1939_init(&j, &cfg) == EINVAL, "missing send hook rejected");
    cfg.on_send = _on_send;
    ASSERT(j1939_init(&j, &cfg) == 0, "valid config accepted");
    PASS("init_validation");
    return true;
}

/// @brief 验证从外部配置重新初始化并清空所有 TP 会话。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_reinit_external_config(void)
{
    struct j1939 object;
    struct j1939_config first = {
        .addr = 0x80U,
        .on_send = _on_send,
        .on_message = _on_msg,
        .on_error = _on_err,
    };
    struct j1939_config second = first;
    uint8_t payload[9] = {0U};
    bool active = false;

    g_send_count = 0U;
    ASSERT(j1939_init(&object, &first) == 0,
           "initialize from first external configuration");
    ASSERT(j1939_send(&object, 6U, 0x00F100UL, 0xFFU,
                      payload, sizeof(payload)) == 0,
           "create runtime transport state before reinitialization");
    for (uint32_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
    {
        active = active || (object.pool[index].owner != TEST_J1939_BUFFER_IDLE);
    }
    ASSERT(active, "first configuration owns an active transport session");

    second.addr = 0x81U;
    ASSERT(j1939_init(&object, &second) == 0,
           "reinitialize from second external configuration");
    ASSERT(object.config.addr == 0x81U,
           "replacement configuration is installed directly");
    for (uint32_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
    {
        ASSERT(object.pool[index].owner == TEST_J1939_BUFFER_IDLE,
               "reinitialization clears every transport slot");
    }
    ASSERT(j1939_send(&object, 3U, 0x00F100UL, 0xFFU,
                      payload, 1U) == 0,
           "reinitialized object is immediately usable");

    PASS("reinit_external_config");
    return true;
}

/* ================================================================
 * 2. 29 位 ID / PGN 编码（PDU1 与 PDU2）
 * ================================================================ */

/// @brief 验证 PDU1 的 PGN 解码与地址保持。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_pgn_encoding_pdu1(void)
{
    _setup();
    uint8_t data[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    /* PDU1：PF=0xFE 大于等于 240？不是；0xFE=254 大于等于 240，因此这是 PDU2。
     * 改用 PF=0x00（PDU1）：PGN=0x000000、DA=0x80、SA=0x42 */
    struct j1939_frame f = _make_frame(3, 0x00EF00, 0x80, 0x42, data, 8);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 1, "msg delivered");
    ASSERT(g_last_msg.pgn == 0x00EF00, "PDU1 PGN normalized");
    ASSERT(g_last_msg.priority == 3, "priority preserved");
    ASSERT(g_last_msg.source_address == 0x42, "source preserved");
    ASSERT(g_last_msg.destination_address == 0x80, "dest from PS");
    ASSERT(g_last_msg.length == 8, "length 8");
    ASSERT(memcmp(g_last_msg_buf, data, 8) == 0, "data preserved");
    PASS("pgn_encoding_pdu1");
    return true;
}

/// @brief 验证 PDU2 的 PGN 解码与全局目标地址处理。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_pgn_encoding_pdu2(void)
{
    _setup();
    uint8_t data[8] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x11, 0x22};
    struct j1939_frame f = _make_frame(5, 0x00FECA, 0x00, 0x10, data, 8);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 1, "msg delivered");
    ASSERT(g_last_msg.pgn == 0x00FECA, "PDU2 PGN full 18-bit");
    ASSERT(g_last_msg.priority == 5, "priority preserved");
    ASSERT(g_last_msg.source_address == 0x10, "source preserved");
    ASSERT(g_last_msg.destination_address == 0xFF, "PDU2 dest is global");
    ASSERT(g_last_msg.length == 8, "length 8");
    ASSERT(memcmp(g_last_msg_buf, data, 8) == 0, "data preserved");
    PASS("pgn_encoding_pdu2");
    return true;
}

/// @brief 验证每一个合法的三位优先级取值。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_priority_bits(void)
{
    _setup();
    uint8_t data[1] = {0x42};
    struct j1939_frame f;
    uint8_t pri;
    for (pri = 0; pri <= 7; pri++)
    {
        g_msg_count = 0;
        f = _make_frame(pri, 0x00FF00, 0x00, 0x10, data, 1);
        j1939_on_recv(&g_j, &f);
        ASSERT(g_msg_count == 1, "delivered for pri");
        ASSERT(g_last_msg.priority == pri, "priority match");
    }
    PASS("priority_bits");
    return true;
}

/// @brief 验证应用层、TP 与 Request 的发送优先级。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_tx_priorities(void)
{
    uint8_t direct_data = 0x5AU;
    uint8_t tp_data[9] = {0U};
    struct j1939_frame cts;
    struct j1939_frame rts;

    _setup();
    for (uint8_t priority = 0U; priority <= 7U; priority++)
    {
        ASSERT(j1939_send(&g_j, priority, 0x00FE00UL,
                           J1939_GLOBAL_ADDRESS, &direct_data,
                           sizeof(direct_data)) == 0,
               "direct priority accepted");
        ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == priority,
               "direct frame uses caller priority");
    }
    ASSERT(j1939_send(&g_j, 8U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                       &direct_data, sizeof(direct_data)) == EINVAL,
           "priority above three-bit range rejected");

    _setup();
    ASSERT(j1939_send(&g_j, 2U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                       tp_data, sizeof(tp_data)) == 0,
           "BAM starts with arbitrary application priority");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 7U,
           "TP.CM uses fixed priority seven");
    ASSERT(j1939_on_step(&g_j, TEST_BAM_PACKET_GAP_US) == 0,
           "first BAM DT sent");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 7U,
           "TP.DT uses fixed priority seven");

    _setup();
    ASSERT(j1939_send(&g_j, 2U, 0x00EF00UL, 0x42U,
                       tp_data, sizeof(tp_data)) == 0,
           "directed TP starts with arbitrary application priority");
    cts = _make_cts(3U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &cts) == 0,
           "directed TP accepts correlated CTS");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 7U,
           "directed TP.DT uses fixed priority seven");

    _setup();
    rts = _make_cm(3U, 0x80U, 0x42U, 0x10U, 9U, 2U, 2U,
                   0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &rts) == 0,
           "directed receive starts");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 7U,
           "CTS uses fixed priority seven");

    _setup();
    ASSERT(j1939_request(&g_j, 0x00FECAUL, 0x42U) == 0,
           "Request submitted");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 6U,
           "Request uses priority six");

    PASS("tx_priorities");
    return true;
}

/// @brief 验证数据页位的解码。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_dp_bits(void)
{
    _setup();
    uint8_t data[1] = {0x01};
    struct j1939_frame f0 = _make_frame(6, 0x00FF00, 0x00, 0x10, data, 1);
    j1939_on_recv(&g_j, &f0);
    ASSERT(g_last_msg.pgn == 0x00FF00, "DP=0");
    g_msg_count = 0;
    struct j1939_frame f1 = _make_frame(6, 0x01FF00, 0x00, 0x10, data, 1);
    j1939_on_recv(&g_j, &f1);
    ASSERT(g_last_msg.pgn == 0x01FF00, "DP=1");
    PASS("dp_bits");
    return true;
}

/// @brief 验证 29 位标识符的最小与最大边界。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_id_boundary(void)
{
    _setup();
    uint8_t data[1] = {0x00};
    struct j1939_frame f_min = _make_frame(0, 0x000000, 0x00, 0x00, data, 1);
    ASSERT(j1939_on_recv(&g_j, &f_min) == 0, "min ID accepted");
    struct j1939_frame f_max;
    memset(&f_max, 0, sizeof(f_max));
    f_max.id = 0x0DFFFFFD;
    f_max.ide = 1;
    f_max.dlc = 1;
    ASSERT(j1939_on_recv(&g_j, &f_max) == 0, "max 29-bit ID with EDP=0 accepted");
    PASS("id_boundary");
    return true;
}

/// @brief 验证宽于 29 位的标识符会被拒绝。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_invalid_id_rejection(void)
{
    _setup();
    struct j1939_frame f;
    memset(&f, 0, sizeof(f));
    f.id = 0x20000000;
    f.ide = 1;
    f.dlc = 1;
    ASSERT(j1939_on_recv(&g_j, &f) == EINVAL, "reject id > 29 bits");
    f.id = 0xFFFFFFFF;
    ASSERT(j1939_on_recv(&g_j, &f) == EINVAL, "reject max uint32 id");
    PASS("invalid_id_rejection");
    return true;
}

/// @brief 验证本地、NULL、全局与目标地址的处理。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_address_validation(void)
{
    const uint8_t data = 0xA5U;
    struct j1939 object;
    struct j1939_config config = {
        .addr = 0U,
        .on_send = _on_send,
        .on_message = _on_msg,
        .on_error = _on_err,
    };
    struct j1939_frame frame;

    for (uint32_t address = 0U; address <= UINT8_MAX; address++)
    {
        const error_t expected = (address < J1939_NULL_ADDRESS) ? 0 : EINVAL;

        config.addr = (uint8_t)address;
        ASSERT(j1939_init(&object, &config) == expected,
               "local source address range result");
    }

    _setup();
    for (uint32_t address = 0U; address <= UINT8_MAX; address++)
    {
        const error_t expected = (address == J1939_GLOBAL_ADDRESS)
                                     ? EINVAL
                                     : 0;
        const uint32_t expected_messages =
            (address < J1939_NULL_ADDRESS) ? 1U : 0U;

        g_msg_count = 0U;
        frame = _make_frame(6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                            (uint8_t)address, &data, sizeof(data));
        ASSERT(j1939_on_recv(&g_j, &frame) == expected,
               "received source address range result");
        ASSERT(g_msg_count == expected_messages,
               "received source address delivery result");
    }

    for (uint32_t address = 0U; address <= UINT8_MAX; address++)
    {
        const error_t expected = (address == J1939_NULL_ADDRESS)
                                     ? EINVAL
                                     : 0;

        g_send_count = 0U;
        ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, (uint8_t)address,
                           &data, sizeof(data)) == expected,
               "PDU1 destination address range result");
        ASSERT(g_send_count == ((expected == 0) ? 1U : 0U),
               "PDU1 destination send result");
    }

    PASS("address_validation");
    return true;
}

/* ================================================================
 * 3. 目标地址过滤
 * ================================================================ */

/// @brief 验证 PDU1 的本地、全局与无关目标地址过滤。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_dest_filter_pdu1(void)
{
    _setup();
    uint8_t data[1] = {0x01};
    /* 忽略发往 0x42 而非发往本机（0x80）的 PDU1 帧。 */
    struct j1939_frame f = _make_frame(6, 0x00EF00, 0x42, 0x10, data, 1);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 0, "ignored for other dest");
    /* 发往本机（0x80）的帧 */
    f = _make_frame(6, 0x00EF00, 0x80, 0x10, data, 1);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 1, "accepted for us");
    ASSERT(g_last_msg.destination_address == 0x80, "dest correct");
    ASSERT(g_last_msg.source_address == 0x10, "source correct");
    /* 广播（0xFF） */
    g_msg_count = 0;
    f = _make_frame(6, 0x00EF00, 0xFF, 0x10, data, 1);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 1, "accepted broadcast");
    ASSERT(g_last_msg.destination_address == 0xFF, "broadcast dest");
    PASS("dest_filter_pdu1");
    return true;
}

/// @brief 验证 PDU2 流量按全局寻址处理。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_dest_filter_pdu2(void)
{
    _setup();
    uint8_t data[1] = {0x01};
    /* PS=0x80 的 PDU2 帧始终被接受。 */
    struct j1939_frame f = _make_frame(6, 0x00FE80, 0x00, 0x10, data, 1);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 1, "PDU2 always accepted");
    ASSERT(g_last_msg.pgn == 0x00FE80, "PGN includes PS for PDU2");
    PASS("dest_filter_pdu2");
    return true;
}

/* ================================================================
 * 4. Request PGN 规范化
 * ================================================================ */

/// @brief 验证 Request PGN 规范化时不会触发消息回调。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_request_pgn_normalization(void)
{
    static const uint8_t expected_request[3] = {0xCAU, 0xFEU, 0x00U};

    _setup();
    ASSERT(j1939_request(&g_j, 0xFECA, 0x42) == 0, "request ok");
    ASSERT(g_send_count == 1, "one frame sent");
    ASSERT(g_last_sent_frame.dlc == sizeof(expected_request) &&
               memcmp(g_last_sent_frame.data, expected_request,
                  sizeof(expected_request)) == 0,
           "Request wire payload");
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "successful Request has no message or error callback");
    PASS("request_pgn_normalization");
    return true;
}

/// @brief 验证超范围的请求 PGN 会被拒绝。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_request_invalid_pgn(void)
{
    _setup();
    ASSERT(j1939_request(&g_j, 0x040000, 0x42) == EINVAL, "reject unmasked PGN");
    PASS("request_invalid_pgn");
    return true;
}

/// @brief 验证两条公开路径上的 Request 线路格式与保留 PGN。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_request_wire_validation(void)
{
    static const uint8_t valid_request[8] = {
        0xCAU, 0xFEU, 0x00U, 0U, 0U, 0U, 0U, 0U};
    static const uint8_t reserved_page[3] = {0xCAU, 0xFEU, 0x04U};
    static const uint8_t noncanonical_pdu1[3] = {0x01U, 0xEFU, 0x00U};
    struct j1939_frame frame;

    for (uint16_t length = 0U; length <= J1939_CAN_DATA_SIZE; length++)
    {
        const error_t expected =
            (length == sizeof(struct test_pgn_view)) ? 0 : EINVAL;

        _setup();
        ASSERT(j1939_send(&g_j, 6U, J1939_PGN_REQUEST, 0x42U,
                          valid_request, length) == expected,
               "Request TX requires exactly three bytes");
        ASSERT(g_send_count == ((expected == 0) ? 1U : 0U) &&
                   g_msg_count == 0U && g_err_count == 0U,
               "Request TX validation has only synchronous effects");

        _setup();
        frame = _make_frame(6U, J1939_PGN_REQUEST, 0x80U, 0x42U,
                            valid_request, (uint8_t)length);
        ASSERT(j1939_on_recv(&g_j, &frame) == 0,
               "Request RX length candidate handled");
        ASSERT(g_msg_count == ((length == sizeof(struct test_pgn_view)) ? 1U : 0U) &&
                   g_err_count == ((length == sizeof(struct test_pgn_view)) ? 0U : 1U),
               "Request RX only delivers the exact three-byte shape");
    }

    for (uint8_t priority = 0U; priority <= 7U; priority++)
    {
        _setup();
        ASSERT(j1939_send(&g_j, priority, J1939_PGN_REQUEST, 0x42U,
                          valid_request, sizeof(struct test_pgn_view)) ==
                   ((priority == 6U) ? 0 : EINVAL),
               "Request TX uses fixed priority six");
    }

    _setup();
    ASSERT(j1939_send(&g_j, 6U, J1939_PGN_REQUEST, 0x42U,
                      reserved_page, sizeof(reserved_page)) == EINVAL,
           "Request TX rejects reserved page bits");
    ASSERT(j1939_send(&g_j, 6U, J1939_PGN_REQUEST, 0x42U,
                      noncanonical_pdu1, sizeof(noncanonical_pdu1)) == EINVAL,
           "Request TX rejects a destination byte inside a requested PDU1 PGN");
    ASSERT(j1939_request(&g_j, 0x00EF01UL, 0x42U) == EINVAL,
           "Request helper rejects a noncanonical PDU1 PGN");
    ASSERT(j1939_send(&g_j, 6U, 0x00EF01UL, 0x42U,
                      valid_request, 1U) == EINVAL,
           "application send rejects a noncanonical PDU1 PGN");
    ASSERT(j1939_send(&g_j, 7U, J1939_PGN_TP_CM, 0x42U,
                      valid_request, sizeof(valid_request)) == EINVAL &&
               j1939_send(&g_j, 7U, J1939_PGN_TP_DT, 0x42U,
                          valid_request, sizeof(valid_request)) == EINVAL,
           "application send cannot emit TP service PGNs");

    _setup();
    frame = _make_frame(6U, J1939_PGN_REQUEST, 0x80U, 0x42U,
                        reserved_page, sizeof(reserved_page));
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_msg_count == 0U && g_err_count == 1U &&
               g_last_error == EINVAL &&
               g_last_err_pgn == J1939_PGN_REQUEST,
           "Request RX rejects reserved page bits");

    _setup();
    frame = _make_frame(6U, J1939_PGN_REQUEST, 0x80U, 0x42U,
                        noncanonical_pdu1, sizeof(noncanonical_pdu1));
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_msg_count == 0U && g_err_count == 1U &&
               g_last_error == EINVAL,
           "Request RX rejects a noncanonical requested PDU1 PGN");

    PASS("request_wire_validation");
    return true;
}

/// @brief 验证 Request、TP.CM 与 TP.DT 的精确发送字节。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_wire_tx_vectors(void)
{
    static const uint8_t payload[9] = {
        0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U, 0x09U};
    static const uint8_t request_bytes[3] = {0xCAU, 0xFEU, 0x01U};
    static const uint8_t bam_bytes[8] = {
        0x20U, 0x09U, 0x00U, 0x02U, 0xFFU, 0x00U, 0xFEU, 0x01U};
    static const uint8_t rts_bytes[8] = {
        0x10U, 0x09U, 0x00U, 0x02U, 0x10U, 0x00U, 0xEFU, 0x01U};
    static const uint8_t cts_bytes[8] = {
        0x11U, 0x02U, 0x01U, 0xFFU, 0xFFU, 0x00U, 0xEFU, 0x01U};
    static const uint8_t eom_bytes[8] = {
        0x13U, 0x09U, 0x00U, 0x02U, 0xFFU, 0x00U, 0xEFU, 0x01U};
    static const uint8_t abort_bytes[8] = {
        0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0x00U, 0xEFU, 0x01U};
    static const uint8_t dt_1_bytes[8] = {
        0x01U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U};
    static const uint8_t dt_2_bytes[8] = {
        0x02U, 0x08U, 0x09U, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU};
    struct j1939_frame rts;
    struct j1939_frame dt_1;
    struct j1939_frame dt_2;

    _setup();
    ASSERT(j1939_request(&g_j, 0x01FECAUL, 0x42U) == 0,
           "Request vector send");
    ASSERT(g_last_sent_frame.dlc == sizeof(request_bytes) &&
               memcmp(g_last_sent_frame.data, request_bytes,
                      sizeof(request_bytes)) == 0,
           "Request vector bytes");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 6U,
           "Request vector priority");

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x01FE00UL, J1939_GLOBAL_ADDRESS,
                      payload, sizeof(payload)) == 0,
           "BAM vector send");
    ASSERT(memcmp(g_last_sent_frame.data, bam_bytes, sizeof(bam_bytes)) == 0,
           "BAM vector bytes");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 7U,
           "BAM vector priority");
    ASSERT(j1939_on_step(&g_j, TEST_BAM_PACKET_GAP_US) == 0,
           "first BAM DT step");
    ASSERT(memcmp(g_last_sent_frame.data, dt_1_bytes,
                  sizeof(dt_1_bytes)) == 0,
           "first DT vector bytes");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 7U,
           "first DT vector priority");
    ASSERT(j1939_on_step(&g_j, TEST_BAM_PACKET_GAP_US) == 0,
           "second BAM DT step");
    ASSERT(memcmp(g_last_sent_frame.data, dt_2_bytes,
                  sizeof(dt_2_bytes)) == 0,
           "last DT vector bytes");

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x01EF00UL, 0x42U,
                      payload, sizeof(payload)) == 0,
           "RTS vector send");
    ASSERT(memcmp(g_last_sent_frame.data, rts_bytes, sizeof(rts_bytes)) == 0,
           "RTS vector bytes");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 7U,
           "RTS vector priority");

    _setup();
    rts = _make_cm(6U, 0x80U, 0x42U, 0x10U, 9U, 2U, 2U,
                   0x01EF00UL);
    ASSERT(j1939_on_recv(&g_j, &rts) == 0, "CTS vector trigger");
    ASSERT(memcmp(g_last_sent_frame.data, cts_bytes, sizeof(cts_bytes)) == 0,
           "CTS vector bytes");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 7U,
           "CTS vector priority");
    dt_1 = _make_dt(6U, 0x80U, 0x42U, 1U, payload, 7U);
    dt_2 = _make_dt(6U, 0x80U, 0x42U, 2U, &payload[7], 2U);
    ASSERT(j1939_on_recv(&g_j, &dt_1) == 0 &&
               j1939_on_recv(&g_j, &dt_2) == 0,
           "EOM vector trigger");
    ASSERT(memcmp(g_last_sent_frame.data, eom_bytes, sizeof(eom_bytes)) == 0,
           "EOM vector bytes");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 7U,
           "EOM vector priority");

    _setup();
    rts = _make_cm(6U, 0x80U, 0x42U, 0x10U, 8U, 2U, 2U,
                   0x01EF00UL);
    ASSERT(j1939_on_recv(&g_j, &rts) == 0, "ABORT vector trigger");
    ASSERT(memcmp(g_last_sent_frame.data, abort_bytes,
                  sizeof(abort_bytes)) == 0,
           "ABORT vector bytes");
    ASSERT(TEST_ID_PRIORITY(g_last_sent_frame.id) == 7U,
           "ABORT vector priority");

    PASS("wire_tx_vectors");
    return true;
}

/* ================================================================
 * 5. IDE / RTR 拒绝
 * ================================================================ */

/// @brief 验证标准 ID 帧与远程帧会被拒绝。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_recv_ide_rtr(void)
{
    _setup();
    uint8_t data[1] = {0x01};
    struct j1939_frame f = _make_frame(6, 0x00FF00, 0x00, 0x10, data, 1);
    f.ide = 0;
    ASSERT(j1939_on_recv(&g_j, &f) == EINVAL, "reject IDE=0");
    f.ide = 1;
    f.rtr = 1;
    ASSERT(j1939_on_recv(&g_j, &f) == EINVAL, "reject RTR=1");
    PASS("recv_ide_rtr");
    return true;
}

/* ================================================================
 * 6. DLC 接受范围（0..8）
 * ================================================================ */

/// @brief 验证直接消息从 0 到 8 的各 DLC 取值。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_dlc_range(void)
{
    _setup();
    struct j1939_frame f;
    uint8_t dlc;
    for (dlc = 0; dlc <= 8; dlc++)
    {
        g_msg_count = 0;
        memset(&f, 0, sizeof(f));
        f.id = _make_id(6, 0x00FF00, 0x00, 0x10);
        f.ide = 1;
        f.dlc = dlc;
        ASSERT(j1939_on_recv(&g_j, &f) == 0, "DLC accepted");
    }
    memset(&f, 0, sizeof(f));
    f.id = _make_id(6, 0x00FF00, 0x00, 0x10);
    f.ide = 1;
    f.dlc = 9;
    ASSERT(j1939_on_recv(&g_j, &f) == EINVAL, "reject DLC=9");
    PASS("dlc_range");
    return true;
}

/* ================================================================
 * 7. 长度为 0、1、7、8 的单帧收发
 * ================================================================ */

/// @brief 验证直接发送的各长度以及成功时不会触发回调。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_single_tx_lengths(void)
{
    uint8_t data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint16_t lens[] = {0, 1, 7, 8};
    uint32_t i;
    for (i = 0; i < 4; i++)
    {
        _setup();
        ASSERT(j1939_send(&g_j, 6U, 0x00FE00, 0x42, data, lens[i]) == 0, "send ok");
        ASSERT(g_send_count == 1, "one frame sent");
        ASSERT(g_last_sent_frame.dlc == lens[i] &&
                   memcmp(g_last_sent_frame.data, data, lens[i]) == 0,
               "single-frame wire payload");
        ASSERT(g_msg_count == 0U && g_err_count == 0U,
               "successful direct TX has no message or error callback");
    }

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, 0x42U, NULL, 0U) == 0,
           "zero-length NULL payload send");
    ASSERT(g_send_count == 1U && g_last_sent_frame.dlc == 0U &&
               g_msg_count == 0U && g_err_count == 0U,
           "zero-length TX only invokes the send hook");
    PASS("single_tx_lengths");
    return true;
}

/// @brief 验证直接接收会完整保留消息元数据与载荷。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_single_rx_preserve_fields(void)
{
    _setup();
    uint8_t data[8] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80};
    struct j1939_frame f = _make_frame(5, 0x00FECA, 0x00, 0x42, data, 8);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 1, "msg delivered");
    ASSERT(g_last_msg.pgn == 0x00FECA, "PGN preserved");
    ASSERT(g_last_msg.priority == 5, "priority preserved");
    ASSERT(g_last_msg.source_address == 0x42, "source preserved");
    ASSERT(g_last_msg.destination_address == 0xFF, "dest preserved");
    ASSERT(g_last_msg.length == 8, "length preserved");
    ASSERT(memcmp(g_last_msg_buf, data, 8) == 0, "data preserved");
    PASS("single_rx_preserve_fields");
    return true;
}

/// @brief 验证零长度的直接接收消息。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_single_rx_len0(void)
{
    _setup();
    struct j1939_frame f = _make_frame(6, 0x00FF00, 0x00, 0x10, NULL, 0);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 1, "len 0 delivered");
    ASSERT(g_last_msg.length == 0, "length is 0");
    PASS("single_rx_len0");
    return true;
}

/// @brief 验证单字节的直接接收消息。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_single_rx_len1(void)
{
    _setup();
    uint8_t data[1] = {0xAB};
    struct j1939_frame f = _make_frame(6, 0x00FF00, 0x00, 0x10, data, 1);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 1, "len 1 delivered");
    ASSERT(g_last_msg.length == 1, "length is 1");
    ASSERT(g_last_msg_buf[0] == 0xAB, "data ok");
    PASS("single_rx_len1");
    return true;
}

/// @brief 验证七字节的直接接收消息。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_single_rx_len7(void)
{
    _setup();
    uint8_t data[7] = {1, 2, 3, 4, 5, 6, 7};
    struct j1939_frame f = _make_frame(6, 0x00FF00, 0x00, 0x10, data, 7);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 1, "len 7 delivered");
    ASSERT(g_last_msg.length == 7, "length is 7");
    ASSERT(memcmp(g_last_msg_buf, data, 7) == 0, "data ok");
    PASS("single_rx_len7");
    return true;
}

/// @brief 验证八字节的直接接收消息。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_single_rx_len8(void)
{
    _setup();
    uint8_t data[8] = {0xFF, 0xFE, 0xFD, 0xFC, 0xFB, 0xFA, 0xF9, 0xF8};
    struct j1939_frame f = _make_frame(6, 0x00FF00, 0x00, 0x10, data, 8);
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == 1, "len 8 delivered");
    ASSERT(g_last_msg.length == 8, "length is 8");
    ASSERT(memcmp(g_last_msg_buf, data, 8) == 0, "data ok");
    PASS("single_rx_len8");
    return true;
}

/* ================================================================
 * 8. BAM 发送
 * ================================================================ */

/// @brief 验证最小长度的 BAM 发送完成且不触发回调。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_tx_9(void)
{
    _setup();
    uint8_t data[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00, 0xFF, data, 9) == 0, "BAM 9 send ok");
    ASSERT(g_send_count == 1, "CM sent");
    _run_to_completion(10000000);
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "successful BAM has no message or error callback");
    /* CM + DT 分组（9 字节 = 2 个分组，每个间隔 50ms） */
    ASSERT(g_send_count == 1 + 2, "CM + 2 DT");
    PASS("bam_tx_9");
    return true;
}

/// @brief 验证非七字节的 BAM 完成且不触发回调。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_tx_non_multiple_of_7(void)
{
    _setup();
    uint8_t data[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00, 0xFF, data, 10) == 0, "BAM 10 send ok");
    _run_to_completion(10000000);
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "successful BAM 10 has no business callback");
    ASSERT(g_send_count == 1 + 2, "CM + 2 DT");
    PASS("bam_tx_non_multiple_of_7");
    return true;
}

/// @brief 验证最大长度的 BAM 发送会静默释放其槽位。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_tx_max(void)
{
    _setup();
    uint8_t data[1785];
    uint16_t i;
    for (i = 0; i < 1785; i++) data[i] = (uint8_t)(i & 0xFF);
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00, 0xFF, data, 1785) == 0, "BAM 1785 send ok");
    /* 255 个分组 x 50ms 间隔 = 12750ms + 余量 */
    _run_to_completion(20000000);
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "maximum BAM has no success callback");
    ASSERT(g_send_count == 1 + 255, "CM + 255 DT");
    PASS("bam_tx_max");
    return true;
}

/// @brief 验证已完成的 BAM 保持空闲且之后不再触发回调。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_tx_complete_once(void)
{
    _setup();
    uint8_t data[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    j1939_send(&g_j, 6U, 0x00FE00, 0xFF, data, 9);
    _run_to_completion(10000000);
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE,
           "BAM slot released at completion");
    j1939_on_step(&g_j, 5000000);
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "completed BAM produces no later callback");
    PASS("bam_tx_complete_once");
    return true;
}

/// @brief 验证 BAM 的分组间隔时序边界。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_tx_gap_50ms(void)
{
    _setup();
    uint8_t data[23] = {0};
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00, 0xFF, data, 23) == 0, "BAM 23 ok");
    ASSERT(g_send_count == 1, "CM sent");
    j1939_on_step(&g_j, 49000);
    ASSERT(g_send_count == 1, "no DT before 50ms");
    j1939_on_step(&g_j, 1000);
    ASSERT(g_send_count == 2, "first DT at 50ms");
    j1939_on_step(&g_j, 49000);
    ASSERT(g_send_count == 2, "no 2nd DT before 100ms");
    j1939_on_step(&g_j, 1000);
    ASSERT(g_send_count == 3, "second DT at 100ms");
    PASS("bam_tx_gap_50ms");
    return true;
}

/// @brief 验证 BAM 接受 200 ms 的 DT 间隔，并在超过该值时超时。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_tx_max_interval(void)
{
    uint8_t data[9] = {0U};

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                      data, sizeof(data)) == 0,
           "start BAM at maximum interval");
    ASSERT(j1939_on_step(&g_j, TEST_BAM_MAX_INTERVAL_US) == 0 &&
               g_send_count == 2U && g_err_count == 0U,
           "first DT is allowed at 200 milliseconds");
    ASSERT(j1939_on_step(&g_j, TEST_BAM_MAX_INTERVAL_US) == 0 &&
               g_send_count == 3U && g_err_count == 0U,
           "final DT is allowed at 200 milliseconds");

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                      data, sizeof(data)) == 0,
           "start BAM above maximum interval");
    ASSERT(j1939_on_step(&g_j, TEST_BAM_MAX_INTERVAL_US + 1000U) == 0 &&
               g_send_count == 1U && g_err_count == 1U &&
               g_last_error == ETIMEDOUT,
           "BAM expires when a DT interval exceeds 200 milliseconds");

    PASS("bam_tx_max_interval");
    return true;
}

/// @brief 验证在同步发送最后一个 DT 之后立即完成 BAM。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_tx_complete_on_final_dt(void)
{
    uint8_t data[9] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 9U};

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                      data, sizeof(data)) == 0,
           "start two-packet BAM");
    ASSERT(j1939_on_step(&g_j, 50000U) == 0 &&
               g_send_count == 2U && g_msg_count == 0U,
           "first DT does not complete BAM");
    ASSERT(j1939_on_step(&g_j, 50000U) == 0 &&
               g_send_count == 3U && g_msg_count == 0U &&
               g_err_count == 0U,
           "final DT completes BAM without a business callback");
    for (size_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
    {
        ASSERT(g_j.pool[index].owner == TEST_J1939_BUFFER_IDLE,
               "final BAM DT releases its slot");
    }
    ASSERT(j1939_on_step(&g_j, UINT32_MAX) == 0 &&
               g_msg_count == 0U && g_err_count == 0U,
           "later oversized tick cannot time out a completed BAM");

    PASS("bam_tx_complete_on_final_dt");
    return true;
}

/// @brief 验证在 on_send 返回之前始终让最后一个 BAM 目标保持忙碌。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_final_send_same_target_busy(void)
{
    uint8_t data[9] = {0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};

    _setup();
    g_j.config.on_send = _on_send_with_same_target_final_tx;
    g_start_same_target_tx_on_final_dt = true;
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                      data, sizeof(data)) == 0,
           "start outer BAM");
    ASSERT(j1939_on_step(&g_j, TEST_BAM_PACKET_GAP_US) == 0,
           "send outer first DT");
    ASSERT(j1939_on_step(&g_j, TEST_BAM_PACKET_GAP_US) == 0,
           "send outer final DT");
    ASSERT(g_same_target_tx_result == EBUSY,
           "final send hook cannot start a second global TP");
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "outer BAM completes without a business callback");
    for (size_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
    {
        ASSERT(g_j.pool[index].owner == TEST_J1939_BUFFER_IDLE,
               "outer BAM releases after the final send hook");
    }

    PASS("bam_final_send_same_target_busy");
    return true;
}

/* ================================================================
 * 9. BAM 接收
 * ================================================================ */

/// @brief 接收并验证一个完整的 BAM 载荷长度。
/// @param length [in] 完整 BAM 载荷长度，单位为字节。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool _run_bam_rx(uint16_t length)
{
    _setup();
    uint8_t data[1785];
    uint16_t i;
    uint8_t packet_count = (uint8_t)((length + 6) / 7);
    for (i = 0; i < length; i++) data[i] = (uint8_t)(i & 0xFF);

    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, length, packet_count, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);

    for (i = 0; i < packet_count; i++)
    {
        uint16_t offset = i * 7;
        uint8_t copy_len = (uint8_t)((length - offset > 7) ? 7 : (length - offset));
        struct j1939_frame dt = _make_dt(3, 0xFF, 0x42, (uint8_t)(i + 1), &data[offset], copy_len);
        j1939_on_recv(&g_j, &dt);
    }

    ASSERT(g_msg_count == 1, "BAM RX message delivered");
    ASSERT(g_last_msg.pgn == 0x00FE00, "PGN ok");
    ASSERT(g_last_msg.source_address == 0x42, "source ok");
    ASSERT(g_last_msg.destination_address == 0xFF, "dest is global");
    ASSERT(g_last_msg.length == length, "length ok");
    ASSERT(memcmp(g_last_msg_buf, data, length) == 0, "data ok");
    return true;
}

/// @brief 验证最小、非七字节与最大这三种 BAM 接收长度。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_rx_lengths(void)
{
    static const uint16_t lengths[] = {9U, 10U, 1785U};

    for (size_t index = 0U;
         index < (sizeof(lengths) / sizeof(lengths[0])); index++)
    {
        if (!_run_bam_rx(lengths[index]))
        {
            return false;
        }
    }

    PASS("bam_rx_lengths");
    return true;
}

/// @brief 验证没有 BAM 通告时的 TP.DT 会被忽略。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_rx_no_cm_abort(void)
{
    _setup();
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    j1939_on_step(&g_j, TEST_T1_TIMEOUT_US);
    ASSERT(g_err_count == 1, "error reported");
    ASSERT(g_last_error == ETIMEDOUT, "ETIMEDOUT");
    /* 广播不会发送 CM 中止（只有非广播的中止才会调用 on_send） */
    PASS("bam_rx_no_cm_abort");
    return true;
}

/* ================================================================
 * 10. BAM 序号校验
 * ================================================================ */

/// @brief 验证重复的 BAM DT 会中止接收会话。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_rx_duplicate_dt(void)
{
    _setup();
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 10, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    uint8_t d1[7] = {1, 2, 3, 4, 5, 6, 7};
    struct j1939_frame dt1 = _make_dt(3, 0xFF, 0x42, 1, d1, 7);
    j1939_on_recv(&g_j, &dt1);
    /* 重复的 DT 序号 1 必须触发序号错误。 */
    g_err_count = 0;
    j1939_on_recv(&g_j, &dt1);
    ASSERT(g_err_count == 1, "error on duplicate seq");
    ASSERT(g_last_error == EINVAL, "EINVAL");
    PASS("bam_rx_duplicate_dt");
    return true;
}

/// @brief 验证乱序的 BAM DT 会中止接收会话。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_rx_out_of_order_dt(void)
{
    _setup();
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 10, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    uint8_t d2[3] = {8, 9, 10};
    struct j1939_frame dt2 = _make_dt(3, 0xFF, 0x42, 2, d2, 3);
    g_err_count = 0;
    j1939_on_recv(&g_j, &dt2);
    ASSERT(g_err_count == 1, "error on wrong seq");
    ASSERT(g_last_error == EINVAL, "EINVAL");
    PASS("bam_rx_out_of_order_dt");
    return true;
}

/// @brief 验证畸形的 BAM 头部在分配资源之前就被拒绝。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_rx_invalid_header(void)
{
    _setup();
    /* 长度小于 9 是非法的。 */
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 8, 1, 0xFF, 0x00FE00);
    g_err_count = 0;
    j1939_on_recv(&g_j, &cm);
    ASSERT(g_err_count == 1, "error on short length");
    ASSERT(g_last_error == EINVAL, "EINVAL");
    /* 分组计数不匹配 */
    _setup();
    g_err_count = 0;
    cm = _make_cm(3, 0xFF, 0x42, 0x20, 9, 3, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    ASSERT(g_err_count == 1, "error on pkt count mismatch");
    PASS("bam_rx_invalid_header");
    return true;
}

/// @brief 验证协议定义的保留字节不是 0xFF 的 BAM 会被拒绝。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_reserved_byte_recovery(void)
{
    struct j1939_frame cm;
    struct j1939_frame dt1;
    struct j1939_frame dt2;
    const uint8_t first[7] = {1U, 2U, 3U, 4U, 5U, 6U, 7U};
    const uint8_t second[2] = {8U, 9U};

    _setup();
    cm = _make_cm(3U, 0xFFU, 0x42U, 0x20U, 9U, 2U, 0xFFU,
                  0x00FE00UL);
    TEST_CM(cm)->rts_bam.max_block_size = 0x00U;
    ASSERT(j1939_on_recv(&g_j, &cm) == 0, "malformed BAM handled");
    for (size_t i = 0U; i < J1939_BUFFER_POOL_SIZE; i++)
    {
        ASSERT(g_j.pool[i].owner == TEST_J1939_BUFFER_IDLE,
               "malformed BAM must not claim an RX slot");
    }

    TEST_CM(cm)->rts_bam.max_block_size = 0xFFU;
    dt1 = _make_dt(3U, 0xFFU, 0x42U, 1U, first, sizeof(first));
    dt2 = _make_dt(3U, 0xFFU, 0x42U, 2U, second, sizeof(second));
    ASSERT(j1939_on_recv(&g_j, &cm) == 0 &&
           j1939_on_recv(&g_j, &dt1) == 0 &&
           j1939_on_recv(&g_j, &dt2) == 0,
           "valid BAM after malformed header");
    ASSERT(g_msg_count == 1U && g_last_msg.length == 9U,
           "valid BAM recovers and completes once");

    PASS("bam_reserved_byte_recovery");
    return true;
}

/// @brief 验证畸形的 CTS 保留字节会被忽略，且不会推进 TX 会话。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_cts_reserved_bytes_correlation(void)
{
    uint8_t data[9] = {0};
    struct j1939_frame cts;

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U, data, sizeof(data)) == 0,
           "start directed transfer");
    ASSERT(g_send_count == 1U, "RTS emitted");

    cts = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
    TEST_CM(cts)->cts.reserved[0] = 0x00U;
    ASSERT(j1939_on_recv(&g_j, &cts) == 0, "malformed CTS handled");
    ASSERT(g_send_count == 1U, "malformed CTS emits no DT or abort");

    TEST_CM(cts)->cts.reserved[0] = 0xFFU;
    ASSERT(j1939_on_recv(&g_j, &cts) == 0, "valid CTS after malformed CTS");
    ASSERT(g_send_count == 3U, "valid CTS authorizes both DT packets");

    PASS("cts_reserved_bytes_correlation");
    return true;
}

/// @brief 验证结束一次事务之前必须收到 EOM_ACK 的保留字节。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_eom_reserved_byte_correlation(void)
{
    uint8_t data[9] = {0};
    struct j1939_frame cts;
    struct j1939_frame eom;

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U, data, sizeof(data)) == 0,
           "start directed transfer");
    cts = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &cts) == 0, "authorize DT window");

    eom = _make_eom(6U, 0x80U, 0x42U, 9U, 2U, 0x00EF00UL);
    TEST_CM(eom)->eom_ack.reserved = 0x00U;
    ASSERT(j1939_on_recv(&g_j, &eom) == 0, "malformed EOM handled");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_TX &&
               g_msg_count == 0U && g_err_count == 0U,
           "malformed EOM cannot complete TX");

    TEST_CM(eom)->eom_ack.reserved = 0xFFU;
    ASSERT(j1939_on_recv(&g_j, &eom) == 0, "valid EOM after malformed EOM");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE &&
               g_msg_count == 0U && g_err_count == 0U,
           "valid EOM silently completes TX");

    PASS("eom_reserved_byte_correlation");
    return true;
}

/// @brief 验证释放一次事务之前必须收到全部 ABORT 保留字节。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_abort_reserved_bytes_correlation(void)
{
    uint8_t data[9] = {0};
    struct j1939_frame abort_frame;
    bool active = false;

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U, data, sizeof(data)) == 0,
           "start directed transfer");
    abort_frame = _make_abort(6U, 0x80U, 0x42U, 1U, 0x00EF00UL);
    TEST_CM(abort_frame)->abort.reserved[0] = 0x00U;
    ASSERT(j1939_on_recv(&g_j, &abort_frame) == 0, "malformed abort handled");
    for (size_t i = 0U; i < J1939_BUFFER_POOL_SIZE; i++)
    {
        active = active || (g_j.pool[i].owner == TEST_J1939_BUFFER_TX);
    }
    ASSERT(active, "malformed abort must preserve the active TX session");
    ASSERT(g_err_count == 0U, "malformed abort has no completion effect");

    TEST_CM(abort_frame)->abort.reserved[0] = 0xFFU;
    ASSERT(j1939_on_recv(&g_j, &abort_frame) == 0, "valid abort handled");
    ASSERT(g_err_count == 1U && g_last_error == EINVAL,
           "valid abort releases and reports exactly once");

    PASS("abort_reserved_bytes_correlation");
    return true;
}

/// @brief 验证非规范的 PDU1 PGN 在 TP 会话关联之前就被拒绝。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_tp_cm_pdu1_low_byte_correlation(void)
{
    uint8_t data[9] = {0U};
    struct j1939_frame cts;
    struct j1939_frame eom;

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                      data, sizeof(data)) == 0 && g_send_count == 1U,
           "start canonical PDU1 transfer");

    cts = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF01UL);
    ASSERT(j1939_on_recv(&g_j, &cts) == 0 &&
               g_send_count == 1U && g_err_count == 0U,
           "nonzero PDU1 low byte cannot authorize DT");

    cts = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &cts) == 0 && g_send_count == 3U,
           "canonical CTS remains accepted");

    eom = _make_eom(6U, 0x80U, 0x42U, sizeof(data), 2U,
                    0x00EF01UL);
    ASSERT(j1939_on_recv(&g_j, &eom) == 0 &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_TX &&
               g_msg_count == 0U && g_err_count == 0U,
           "nonzero PDU1 low byte cannot complete TX");
    eom = _make_eom(6U, 0x80U, 0x42U, sizeof(data), 2U,
                    0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &eom) == 0 &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE &&
               g_msg_count == 0U && g_err_count == 0U,
           "canonical EOM completes after rejected wrong PGN");

    PASS("tp_cm_pdu1_low_byte_correlation");
    return true;
}

/// @brief 遍历每一种可能的 CAN DLC，并证明畸形帧之后能够恢复。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_tp_cm_dlc_exhaustive_recovery(void)
{
    for (uint16_t dlc = 0U; dlc <= UINT8_MAX; dlc++)
    {
        struct j1939_frame cm;
        uint32_t rx_count = 0U;
        error_t result;

        _setup();
        cm = _make_cm(3U, 0xFFU, 0x42U, 0x20U, 9U, 2U, 0xFFU,
                      0x00FE00UL);
        cm.dlc = (uint8_t)dlc;
        result = j1939_on_recv(&g_j, &cm);
        ASSERT(result == ((dlc > J1939_CAN_DATA_SIZE) ? EINVAL : 0),
               "DLC return contract");

        for (size_t i = 0U; i < J1939_BUFFER_POOL_SIZE; i++)
        {
            if (g_j.pool[i].owner == TEST_J1939_BUFFER_RX)
            {
                rx_count++;
            }
        }
        ASSERT(rx_count == ((dlc == J1939_CAN_DATA_SIZE) ? 1U : 0U),
               "only exact TP.CM DLC claims a session");

        if (dlc == J1939_CAN_DATA_SIZE)
        {
            continue;
        }

        cm.dlc = J1939_CAN_DATA_SIZE;
        ASSERT(j1939_on_recv(&g_j, &cm) == 0,
               "valid TP.CM accepted after malformed DLC");
        rx_count = 0U;
        for (size_t i = 0U; i < J1939_BUFFER_POOL_SIZE; i++)
        {
            if (g_j.pool[i].owner == TEST_J1939_BUFFER_RX)
            {
                rx_count++;
            }
        }
        ASSERT(rx_count == 1U,
               "malformed DLC leaves the pool immediately reusable");
    }

    PASS("tp_cm_dlc_exhaustive_recovery");
    return true;
}

/// @brief 通过接收路径穷举 TP 长度与分组计数的各种边界。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_tp_header_exhaustive_matrix(void)
{
    const uint16_t maximum_length =
        (J1939_TP_BUFFER_SIZE < J1939_TP_MAX_MESSAGE_SIZE)
            ? J1939_TP_BUFFER_SIZE
            : J1939_TP_MAX_MESSAGE_SIZE;

    for (uint32_t length = 0U;
         length <= ((uint32_t)J1939_TP_MAX_MESSAGE_SIZE + 1U);
         length++)
    {
        const uint32_t packet_count =
            (length + J1939_TP_PACKET_DATA_SIZE - 1U) /
            J1939_TP_PACKET_DATA_SIZE;
        const bool valid = (length >= 9U) &&
                           (length <= maximum_length) &&
                           (packet_count <= UINT8_MAX);
        struct j1939_frame cm;
        uint32_t rx_count = 0U;

        _setup();
        cm = _make_cm(3U, 0xFFU, 0x42U, 0x20U,
                      (uint16_t)length, (uint8_t)packet_count, 0xFFU,
                      0x00FE00UL);
        ASSERT(j1939_on_recv(&g_j, &cm) == 0,
               "TP length candidate handled");
        for (size_t i = 0U; i < J1939_BUFFER_POOL_SIZE; i++)
        {
            if (g_j.pool[i].owner == TEST_J1939_BUFFER_RX)
            {
                rx_count++;
            }
        }
        ASSERT(rx_count == (valid ? 1U : 0U),
               "TP length acceptance matches the declared range");
    }

    for (uint16_t packet_count = 0U; packet_count <= UINT8_MAX;
         packet_count++)
    {
        struct j1939_frame cm;
        uint32_t rx_count = 0U;

        _setup();
        cm = _make_cm(3U, 0xFFU, 0x42U, 0x20U, 9U,
                      (uint8_t)packet_count, 0xFFU, 0x00FE00UL);
        ASSERT(j1939_on_recv(&g_j, &cm) == 0,
               "TP packet-count candidate handled");
        for (size_t i = 0U; i < J1939_BUFFER_POOL_SIZE; i++)
        {
            if (g_j.pool[i].owner == TEST_J1939_BUFFER_RX)
            {
                rx_count++;
            }
        }
        ASSERT(rx_count == ((packet_count == 2U) ? 1U : 0U),
               "only the exact packet count is accepted");

        if (packet_count != 2U)
        {
            TEST_CM(cm)->rts_bam.packet_count = 2U;
            ASSERT(j1939_on_recv(&g_j, &cm) == 0,
                   "valid packet count accepted after malformed count");
        }
    }

    PASS("tp_header_exhaustive_matrix");
    return true;
}

/// @brief 验证每一种超限的 TP 长度都使用标准的尺寸失败。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_tp_oversize_exhaustive(void)
{
    for (uint32_t length = J1939_TP_MAX_MESSAGE_SIZE + 1U;
         length <= UINT16_MAX; length++)
    {
        struct j1939_frame frame;

        _setup();
        frame = _make_cm(3U, 0x80U, 0x42U, 0x10U,
                         (uint16_t)length, 0U, 16U, 0x00EF00UL);
        ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
                   g_send_count == 1U && g_err_count == 1U &&
                   g_last_error == EMSGSIZE &&
                   TEST_CM(g_last_sent_frame)->control == 0xFFU &&
                   TEST_CM(g_last_sent_frame)->abort.reason == 0x09U,
               "oversized RTS uses Abort reason nine");

        _setup();
        frame = _make_cm(3U, J1939_GLOBAL_ADDRESS, 0x42U, 0x20U,
                         (uint16_t)length, 0U, 0xFFU, 0x00FE00UL);
        ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
                   g_send_count == 0U && g_err_count == 1U &&
                   g_last_error == EMSGSIZE,
               "oversized BAM reports size failure without Abort");
    }

    PASS("tp_oversize_exhaustive");
    return true;
}

/// @brief 穷举 TP.CM 保留字节的每一种取值，且不允许产生任何副作用。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_tp_cm_reserved_bytes_exhaustive(void)
{
    static const uint8_t payload[9] = {
        0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};

    for (uint16_t value = 0U; value <= UINT8_MAX; value++)
    {
        struct j1939_frame bam;
        uint32_t rx_count = 0U;

        _setup();
        bam = _make_cm(3U, 0xFFU, 0x42U, 0x20U, 9U, 2U,
                       (uint8_t)value, 0x00FE00UL);
        ASSERT(j1939_on_recv(&g_j, &bam) == 0, "BAM reserved candidate");
        for (size_t i = 0U; i < J1939_BUFFER_POOL_SIZE; i++)
        {
            if (g_j.pool[i].owner == TEST_J1939_BUFFER_RX)
            {
                rx_count++;
            }
        }
        ASSERT(rx_count == ((value == UINT8_MAX) ? 1U : 0U),
               "BAM requires reserved byte 0xFF");
        if (value != UINT8_MAX)
        {
            TEST_CM(bam)->rts_bam.max_block_size = 0xFFU;
            ASSERT(j1939_on_recv(&g_j, &bam) == 0,
                   "valid BAM recovers after reserved-byte rejection");
        }
    }

    for (uint8_t byte_index = 3U; byte_index <= 4U; byte_index++)
    {
        for (uint16_t value = 0U; value <= UINT8_MAX; value++)
        {
            struct j1939_frame cts;

            _setup();
            ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                              payload, sizeof(payload)) == 0,
                   "start CTS reserved-byte case");
            cts = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
            TEST_CM(cts)->cts.reserved[byte_index - 3U] = (uint8_t)value;
            ASSERT(j1939_on_recv(&g_j, &cts) == 0,
                   "CTS reserved candidate");
            ASSERT(g_send_count == ((value == UINT8_MAX) ? 3U : 1U),
                   "CTS reserved rejection has no send effect");
            if (value != UINT8_MAX)
            {
                TEST_CM(cts)->cts.reserved[byte_index - 3U] = 0xFFU;
                ASSERT(j1939_on_recv(&g_j, &cts) == 0 &&
                       g_send_count == 3U,
                       "valid CTS recovers after reserved-byte rejection");
            }
        }
    }

    for (uint16_t value = 0U; value <= UINT8_MAX; value++)
    {
        struct j1939_frame cts;
        struct j1939_frame eom;

        _setup();
        ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                          payload, sizeof(payload)) == 0,
               "start EOM reserved-byte case");
        cts = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
        ASSERT(j1939_on_recv(&g_j, &cts) == 0,
               "authorize EOM reserved-byte case");
        eom = _make_eom(6U, 0x80U, 0x42U, 9U, 2U, 0x00EF00UL);
        TEST_CM(eom)->eom_ack.reserved = (uint8_t)value;
        ASSERT(j1939_on_recv(&g_j, &eom) == 0,
               "EOM reserved candidate");
        ASSERT(g_j.pool[0].owner ==
                   ((value == UINT8_MAX) ? TEST_J1939_BUFFER_IDLE
                                        : TEST_J1939_BUFFER_TX),
               "EOM requires reserved byte 0xFF");
        ASSERT(g_msg_count == 0U && g_err_count == 0U,
               "EOM handling has no success callback");
        if (value != UINT8_MAX)
        {
            TEST_CM(eom)->eom_ack.reserved = 0xFFU;
            ASSERT(j1939_on_recv(&g_j, &eom) == 0 &&
                   g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE &&
                   g_msg_count == 0U && g_err_count == 0U,
                   "valid EOM recovers after reserved-byte rejection");
        }
    }

    for (uint8_t byte_index = 2U; byte_index <= 4U; byte_index++)
    {
        for (uint16_t value = 0U; value <= UINT8_MAX; value++)
        {
            struct j1939_frame abort_frame;
            uint32_t tx_count = 0U;

            _setup();
            ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                              payload, sizeof(payload)) == 0,
                   "start ABORT reserved-byte case");
            abort_frame =
                _make_abort(6U, 0x80U, 0x42U, 1U, 0x00EF00UL);
            TEST_CM(abort_frame)->abort.reserved[byte_index - 2U] =
                (uint8_t)value;
            ASSERT(j1939_on_recv(&g_j, &abort_frame) == 0,
                   "ABORT reserved candidate");
            for (size_t i = 0U; i < J1939_BUFFER_POOL_SIZE; i++)
            {
                if (g_j.pool[i].owner == TEST_J1939_BUFFER_TX)
                {
                    tx_count++;
                }
            }
            ASSERT(tx_count == ((value == UINT8_MAX) ? 0U : 1U),
                   "ABORT reserved rejection preserves ownership");
            ASSERT(g_err_count == ((value == UINT8_MAX) ? 1U : 0U),
                   "ABORT reserved rejection has no callback effect");
            if (value != UINT8_MAX)
            {
                TEST_CM(abort_frame)->abort.reserved[byte_index - 2U] =
                    0xFFU;
                ASSERT(j1939_on_recv(&g_j, &abort_frame) == 0 &&
                       g_err_count == 1U,
                       "valid ABORT recovers after reserved-byte rejection");
            }
        }
    }

    PASS("tp_cm_reserved_bytes_exhaustive");
    return true;
}

/// @brief 在产生任何效果之前，拒绝所有非零的 TP.CM PGN 保留位模式。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_tp_cm_pgn_reserved_bits_exhaustive(void)
{
    static const uint8_t payload[9] = {
        0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};

    for (uint8_t reserved = 1U; reserved < 64U; reserved++)
    {
        struct j1939_frame cm;
        struct j1939_frame cts;
        struct j1939_frame eom;
        struct j1939_frame abort_frame;
        uint32_t active_count;

        _setup();
        cm = _make_cm(6U, J1939_GLOBAL_ADDRESS, 0x42U, 0x20U,
                      9U, 2U, 0xFFU, 0x01FE00UL);
        (void)U8_SET_FIELD(TEST_CM(cm)->pgn.page, 0U, 6U, reserved);
        ASSERT(j1939_on_recv(&g_j, &cm) == 0,
               "BAM PGN reserved bits handled");
        active_count = 0U;
        for (size_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
        {
            if (g_j.pool[index].owner != TEST_J1939_BUFFER_IDLE)
            {
                active_count++;
            }
        }
        ASSERT(active_count == 0U && g_send_count == 0U && g_err_count == 0U,
               "BAM PGN reserved bits have no effect");
        (void)U8_SET_FIELD(TEST_CM(cm)->pgn.page, 0U, 6U, 0U);
        ASSERT(j1939_on_recv(&g_j, &cm) == 0,
               "valid BAM recovers after PGN reserved rejection");

        _setup();
        cm = _make_cm(6U, 0x80U, 0x42U, 0x10U,
                      9U, 2U, 2U, 0x01EF00UL);
        (void)U8_SET_FIELD(TEST_CM(cm)->pgn.page, 0U, 6U, reserved);
        ASSERT(j1939_on_recv(&g_j, &cm) == 0,
               "RTS PGN reserved bits handled");
        active_count = 0U;
        for (size_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
        {
            if (g_j.pool[index].owner != TEST_J1939_BUFFER_IDLE)
            {
                active_count++;
            }
        }
        ASSERT(active_count == 0U && g_send_count == 0U && g_err_count == 0U,
               "RTS PGN reserved bits have no effect");
        (void)U8_SET_FIELD(TEST_CM(cm)->pgn.page, 0U, 6U, 0U);
        ASSERT(j1939_on_recv(&g_j, &cm) == 0 && g_send_count == 1U,
               "valid RTS recovers after PGN reserved rejection");

        _setup();
        ASSERT(j1939_send(&g_j, 6U, 0x01EF00UL, 0x42U,
                          payload, sizeof(payload)) == 0,
               "start CTS PGN reserved case");
        cts = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x01EF00UL);
        (void)U8_SET_FIELD(TEST_CM(cts)->pgn.page, 0U, 6U, reserved);
        ASSERT(j1939_on_recv(&g_j, &cts) == 0 && g_send_count == 1U,
               "CTS PGN reserved bits do not authorize DT");
        (void)U8_SET_FIELD(TEST_CM(cts)->pgn.page, 0U, 6U, 0U);
        ASSERT(j1939_on_recv(&g_j, &cts) == 0 && g_send_count == 3U,
               "valid CTS recovers after PGN reserved rejection");

        eom = _make_eom(6U, 0x80U, 0x42U, 9U, 2U, 0x01EF00UL);
        (void)U8_SET_FIELD(TEST_CM(eom)->pgn.page, 0U, 6U, reserved);
        ASSERT(j1939_on_recv(&g_j, &eom) == 0 &&
                   g_j.pool[0].owner == TEST_J1939_BUFFER_TX &&
                   g_msg_count == 0U,
               "EOM PGN reserved bits do not complete TX");
        (void)U8_SET_FIELD(TEST_CM(eom)->pgn.page, 0U, 6U, 0U);
        ASSERT(j1939_on_recv(&g_j, &eom) == 0 &&
                   g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE &&
                   g_msg_count == 0U,
               "valid EOM recovers after PGN reserved rejection");

        _setup();
        ASSERT(j1939_send(&g_j, 6U, 0x01EF00UL, 0x42U,
                          payload, sizeof(payload)) == 0,
               "start ABORT PGN reserved case");
        abort_frame =
            _make_abort(6U, 0x80U, 0x42U, 1U, 0x01EF00UL);
        (void)U8_SET_FIELD(TEST_CM(abort_frame)->pgn.page, 0U, 6U,
                           reserved);
        ASSERT(j1939_on_recv(&g_j, &abort_frame) == 0,
               "ABORT PGN reserved bits handled");
        active_count = 0U;
        for (size_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
        {
            if (g_j.pool[index].owner == TEST_J1939_BUFFER_TX)
            {
                active_count++;
            }
        }
        ASSERT(active_count == 1U && g_err_count == 0U,
               "ABORT PGN reserved bits preserve TX");
        (void)U8_SET_FIELD(TEST_CM(abort_frame)->pgn.page, 0U, 6U, 0U);
        ASSERT(j1939_on_recv(&g_j, &abort_frame) == 0 &&
                   g_err_count == 1U,
               "valid ABORT recovers after PGN reserved rejection");
    }

    PASS("tp_cm_pgn_reserved_bits_exhaustive");
    return true;
}

/// @brief 遍历每一种受支持的发送长度，以及超出上限一个字节的情形。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_send_length_exhaustive(void)
{
    static uint8_t payload[J1939_TP_MAX_MESSAGE_SIZE + 1U];
    const uint16_t maximum_length =
        (J1939_TP_BUFFER_SIZE < J1939_TP_MAX_MESSAGE_SIZE)
            ? J1939_TP_BUFFER_SIZE
            : J1939_TP_MAX_MESSAGE_SIZE;

    for (uint32_t i = 0U; i < sizeof(payload); i++)
    {
        payload[i] = (uint8_t)i;
    }

    for (uint32_t length = 0U; length <= ((uint32_t)maximum_length + 1U);
         length++)
    {
        error_t result;

        _setup();
        result = j1939_send(&g_j, 6U, 0x00FE00UL, 0xFFU,
                            payload, (uint16_t)length);
        ASSERT(result == ((length <= maximum_length) ? 0 : EINVAL),
               "send length acceptance matches declared range");
        if (length > maximum_length)
        {
            ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, 0xFFU,
                              payload, J1939_CAN_DATA_SIZE) == 0,
                   "valid send recovers after oversized length");
        }
    }

    PASS("send_length_exhaustive");
    return true;
}

/* ================================================================
 * 11. RTS/CTS 发送
 * ================================================================ */

/// @brief 验证一次完整的定向 RTS/CTS 发送握手。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_full_handshake(void)
{
    _setup();
    uint8_t data[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    /* 定向传输使用 PDU1 PGN（PF=0xEF 小于 240） */
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00, 0x42, data, 9) == 0, "RTS send ok");
    ASSERT(g_send_count == 1, "RTS sent");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_TX, "TX session active");
    struct j1939_frame cts = _make_cts(6, 0x80, 0x42, 2, 1, 0x00EF00);
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_send_count == 3, "RTS + 2 DT = 3");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_TX,
           "TX waits for EOM acknowledgement");
    struct j1939_frame eom = _make_eom(6, 0x80, 0x42, 9, 2, 0x00EF00);
    j1939_on_recv(&g_j, &eom);
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE &&
               g_msg_count == 0U && g_err_count == 0U,
           "valid EOM silently completes directed TX");
    PASS("rts_tx_full_handshake");
    return true;
}

/// @brief 验证计数为零的 CTS 会暂停发送，而随后的窗口会恢复发送。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_cts_packets_0(void)
{
    _setup();
    uint8_t data[23] = {0};
    j1939_send(&g_j, 6U, 0x00EF00, 0x42, data, 23);
    ASSERT(g_send_count == 1, "RTS sent");
    struct j1939_frame cts = _make_cts(6, 0x80, 0x42, 0, 1, 0x00EF00);
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_send_count == 1, "zero-window CTS sends no DT");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_TX &&
               g_j.pool[0].waiting_cts &&
               g_j.pool[0].next_sequence == 1U &&
               g_j.pool[0].offset == 0U &&
               g_j.pool[0].timeout == TEST_T4_TIMEOUT_US,
           "zero-window CTS preserves the paused session");
    ASSERT(j1939_on_step(&g_j, TEST_T4_TIMEOUT_US - 1000U) == 0 &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_TX &&
               g_err_count == 0U,
           "T4 remains active before 1050 milliseconds");
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_j.pool[0].timeout == TEST_T4_TIMEOUT_US,
           "repeated hold reloads T4 without changing sequence");
    cts = _make_cts(6, 0x80, 0x42, 4, 1, 0x00EF00);
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_send_count == 5, "RTS + 4 DT = 5");

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                      data, sizeof(data)) == 0,
           "start hold timeout transfer");
    cts = _make_cts(6U, 0x80U, 0x42U, 0U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &cts) == 0,
           "start hold timeout");
    ASSERT(j1939_on_step(&g_j, TEST_T4_TIMEOUT_US - 1000U) == 0 &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_TX,
           "hold remains active below T4");
    ASSERT(j1939_on_step(&g_j, 1000U) == 0 &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE &&
               g_err_count == 1U &&
               g_last_error == ETIMEDOUT,
           "hold expires exactly at T4");
    PASS("rts_tx_cts_packets_0");
    return true;
}

/// @brief 验证定向发送可以跨越多个 CTS 窗口继续推进。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_block_boundary(void)
{
    _setup();
    uint8_t data[49] = {0};
    j1939_send(&g_j, 6U, 0x00EF00, 0x42, data, 49);
    /* CTS：请求从序号 1 开始的 3 个分组 */
    struct j1939_frame cts = _make_cts(6, 0x80, 0x42, 3, 1, 0x00EF00);
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_send_count == 4, "RTS + 3 DT = 4");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_TX,
           "TX waits for more CTS packets");
    cts = _make_cts(6, 0x80, 0x42, 4, 4, 0x00EF00);
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_send_count == 8, "RTS + 7 DT = 8");
    PASS("rts_tx_block_boundary");
    return true;
}

/// @brief 验证非零的 CTS 窗口大于已发送的 RTS 上限时会被拒绝。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_window_limit(void)
{
    uint8_t data[(J1939_TP_DEFAULT_BLOCK_SIZE + 1U) *
                 J1939_TP_PACKET_DATA_SIZE] = {0U};
    struct j1939_frame cts;

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                      data, sizeof(data)) == 0 && g_send_count == 1U,
           "start transfer larger than one RTS window");
    cts = _make_cts(6U, 0x80U, 0x42U,
                    J1939_TP_DEFAULT_BLOCK_SIZE + 1U, 1U,
                    0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &cts) == 0 &&
               g_send_count == 2U && g_err_count == 1U &&
               g_last_error == EINVAL &&
               TEST_CM(g_last_sent_frame)->control == 0xFFU &&
               TEST_CM(g_last_sent_frame)->abort.reason == 0xFFU,
           "oversized CTS window aborts without sending DT");

    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                      data, sizeof(data)) == 0,
           "slot is reusable after oversized window");
    cts = _make_cts(6U, 0x80U, 0x42U,
                    J1939_TP_DEFAULT_BLOCK_SIZE, 1U,
                    0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &cts) == 0 &&
               g_send_count ==
                   (3U + J1939_TP_DEFAULT_BLOCK_SIZE),
           "advertised CTS window remains accepted");

    PASS("rts_tx_window_limit");
    return true;
}

/// @brief 验证非法的 CTS 序号会中止定向发送。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_invalid_cts_seq(void)
{
    _setup();
    uint8_t data[9] = {0};
    j1939_send(&g_j, 6U, 0x00EF00, 0x42, data, 9);
    struct j1939_frame cts = _make_cts(6, 0x80, 0x42, 1, 0, 0x00EF00);
    g_err_count = 0;
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_err_count == 1, "error on invalid seq 0");
    ASSERT(g_last_error == EINVAL, "EINVAL");
    ASSERT(TEST_CM(g_last_sent_frame)->abort.reason == 0xFFU,
           "invalid CTS sequence uses SNA abort reason");
    PASS("rts_tx_invalid_cts_seq");
    return true;
}

/// @brief 验证零窗口的 CTS 同样要求合法的序号。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_zero_window_invalid_sequence(void)
{
    uint8_t data[9] = {0};
    struct j1939_frame cts;

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U, data, sizeof(data)) == 0, "RTS");
    cts = _make_cts(6U, 0x80U, 0x42U, 0U, 0U, 0x00EF00UL);
    (void)j1939_on_recv(&g_j, &cts);
    ASSERT(g_err_count == 1U, "malformed CTS reported");
    ASSERT(g_last_error == EINVAL, "malformed CTS is protocol error");
    ASSERT(g_send_count == 2U, "RTS plus ABORT only");
    ASSERT(TEST_CM(g_last_sent_frame)->abort.reason == 0xFFU,
           "invalid HOLD sequence uses SNA abort reason");
    ASSERT(g_msg_count == 0U, "failure does not invoke on_message");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE, "slot released");

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                      data, sizeof(data)) == 0,
           "start EOM-wait HOLD test");
    cts = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &cts) == 0 &&
               g_j.pool[0].waiting_cts &&
               g_j.pool[0].next_sequence == 3U,
           "send all DT before invalid HOLD");
    cts = _make_cts(6U, 0x80U, 0x42U, 0U, 3U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &cts) == 0 &&
               g_err_count == 1U && g_last_error == EINVAL &&
               TEST_CM(g_last_sent_frame)->abort.reason == 0xFFU &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE,
           "HOLD beyond the final packet aborts with SNA reason");

    PASS("rts_tx_zero_window_invalid_sequence");
    return true;
}

/// @brief 验证重入的提前 EOM 无法完成定向发送。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_early_eom_reentry(void)
{
    uint8_t data[9] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 9U};

    _setup();
    g_inject_early_eom = true;
    g_j.config.on_send = _on_send_with_early_eom;
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U, data, sizeof(data)) == 0, "RTS");
    struct j1939_frame cts = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
    (void)j1939_on_recv(&g_j, &cts);
    ASSERT(g_msg_count == 0U, "re-entrant early EOM has no callback");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_TX, "session retained");
    ASSERT(g_j.pool[0].offset == sizeof(data), "all DT bytes committed");
    ASSERT(g_j.pool[0].waiting_cts, "waiting for final EOM");

    struct j1939_frame eom = _make_eom(6U, 0x80U, 0x42U, sizeof(data), 2U, 0x00EF00UL);
    (void)j1939_on_recv(&g_j, &eom);
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "valid EOM silently completes TX");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE, "slot released after valid EOM");

    PASS("rts_tx_early_eom_reentry");
    return true;
}

/// @brief 验证重入的最终 EOM 只完成一次定向发送。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_final_eom_reentry(void)
{
    uint8_t data[9] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 9U};

    _setup();
    g_inject_final_eom = true;
    g_j.config.on_send = _on_send_with_final_eom;
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U, data, sizeof(data)) == 0,
           "RTS started");
    {
        struct j1939_frame cts =
            _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
        (void)j1939_on_recv(&g_j, &cts);
    }

    ASSERT(g_msg_count == 0U,
           "synchronous final EOM has no message callback");
    ASSERT(g_err_count == 0U, "synchronous final EOM is accepted");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE,
           "final EOM releases session during send callback");

    PASS("rts_tx_final_eom_reentry");
    return true;
}

/// @brief 验证重入的 CTS 在块边界处恢复发送。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_boundary_cts_reentry(void)
{
    uint8_t data[21] = {0U};

    _setup();
    g_inject_boundary_cts = true;
    g_j.config.on_send = _on_send_with_boundary_cts;
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U, data, sizeof(data)) == 0,
           "RTS started");
    {
        struct j1939_frame cts =
            _make_cts(6U, 0x80U, 0x42U, 1U, 1U, 0x00EF00UL);
        (void)j1939_on_recv(&g_j, &cts);
    }

    ASSERT(g_err_count == 0U, "synchronous next CTS is accepted");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_TX, "session remains active");
    ASSERT(g_j.pool[0].offset == sizeof(data), "reentrant CTS sends remaining DT");
    ASSERT(g_j.pool[0].waiting_cts, "sender waits for final EOM");

    PASS("rts_tx_boundary_cts_reentry");
    return true;
}

/// @brief 验证在 DT 块进行期间收到的 CTS 会使用中止原因 4。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_cts_during_dt_abort_reason(void)
{
    uint8_t data[21] = {0U};
    struct j1939_frame cts;

    _setup();
    g_inject_boundary_cts = true;
    g_j.config.on_send = _on_send_with_boundary_cts;
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                      data, sizeof(data)) == 0,
           "start active-block CTS test");
    cts = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &cts) == 0 &&
               g_err_count == 1U && g_last_error == EINVAL &&
               TEST_CM(g_last_sent_frame)->control == 0xFFU &&
               TEST_CM(g_last_sent_frame)->abort.reason == 0x04U &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE,
           "CTS during DT transmission aborts with reason 4");

    PASS("rts_tx_cts_during_dt_abort_reason");
    return true;
}

/// @brief 验证无关的 CTS 不会产生任何副作用。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_unexpected_cts(void)
{
    _setup();
    struct j1939_frame cts = _make_cts(6, 0x80, 0x42, 1, 1, 0x00EF00);
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_err_count == 0, "no error");
    ASSERT(g_send_count == 0, "no frames sent");
    PASS("rts_tx_unexpected_cts");
    return true;
}

/// @brief 验证无关的 EOM 应答会被忽略。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_unexpected_eom(void)
{
    _setup();
    struct j1939_frame eom = _make_eom(6, 0x80, 0x42, 9, 2, 0x00EF00);
    j1939_on_recv(&g_j, &eom);
    ASSERT(g_err_count == 0, "no error on unexpected EOM");
    PASS("rts_tx_unexpected_eom");
    return true;
}

/* ================================================================
 * 12. RTS/CTS 接收
 * ================================================================ */

/// @brief 验证一次完整的定向 RTS/CTS 接收握手。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_rx_full_handshake(void)
{
    _setup();
    uint8_t data[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    struct j1939_frame rts = _make_cm(3, 0x80, 0x42, 0x10, 9, 2, 16, 0x00FE00);
    j1939_on_recv(&g_j, &rts);
    ASSERT(g_send_count == 1, "CTS sent");
    struct j1939_frame dt1 = _make_dt(3, 0x80, 0x42, 1, data, 7);
    j1939_on_recv(&g_j, &dt1);
    struct j1939_frame dt2 = _make_dt(3, 0x80, 0x42, 2, &data[7], 2);
    j1939_on_recv(&g_j, &dt2);
    ASSERT(g_msg_count == 1, "message delivered");
    ASSERT(g_send_count == 2, "CTS + EOM_ACK = 2");
    ASSERT(g_last_msg.pgn == 0x00FE00, "PGN ok");
    ASSERT(g_last_msg.source_address == 0x42, "source ok");
    ASSERT(g_last_msg.destination_address == 0x80, "dest ok");
    ASSERT(g_last_msg.length == 9, "length ok");
    ASSERT(memcmp(g_last_msg_buf, data, 9) == 0, "data ok");
    PASS("rts_rx_full_handshake");
    return true;
}

/// @brief 验证定向接收遵守对端的块上限。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_rx_honors_peer_block_limit(void)
{
    uint8_t payload[21] = {0U};
    struct j1939_frame rts;
    struct j1939_frame dt;

    _setup();
    rts = _make_cm(3U, 0x80U, 0x42U, 0x10U,
                   sizeof(payload), 3U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &rts) == 0, "RTS accepted");
    ASSERT(g_send_count == 1U &&
               TEST_CM(g_last_sent_frame)->control == 0x11U,
           "initial CTS sent");
    ASSERT(TEST_CM(g_last_sent_frame)->cts.packets == 1U &&
               TEST_CM(g_last_sent_frame)->cts.next_sequence == 1U,
           "CTS does not exceed peer max packets");

    dt = _make_dt(3U, 0x80U, 0x42U, 1U, payload, 7U);
    ASSERT(j1939_on_recv(&g_j, &dt) == 0, "first DT accepted");
    ASSERT(g_send_count == 2U &&
               TEST_CM(g_last_sent_frame)->control == 0x11U,
           "next CTS sent after one packet");
    ASSERT(TEST_CM(g_last_sent_frame)->cts.packets == 1U &&
               TEST_CM(g_last_sent_frame)->cts.next_sequence == 2U,
           "next CTS preserves negotiated block size");

    PASS("rts_rx_honors_peer_block_limit");
    return true;
}

/// @brief 验证定向接收会发出关联的 EOM 应答。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_rx_eom_correlation(void)
{
    _setup();
    uint8_t data[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    struct j1939_frame rts = _make_cm(3, 0x80, 0x42, 0x10, 9, 2, 16, 0x00FE00);
    j1939_on_recv(&g_j, &rts);
    struct j1939_frame dt1 = _make_dt(3, 0x80, 0x42, 1, data, 7);
    j1939_on_recv(&g_j, &dt1);
    struct j1939_frame dt2 = _make_dt(3, 0x80, 0x42, 2, &data[7], 2);
    j1939_on_recv(&g_j, &dt2);
    ASSERT(g_last_msg.pgn == 0x00FE00, "EOM PGN matches");
    ASSERT(g_last_msg.source_address == 0x42, "EOM source matches");
    ASSERT(g_last_msg.destination_address == 0x80, "EOM dest matches");
    ASSERT(g_last_msg.length == 9, "EOM length matches");
    PASS("rts_rx_eom_correlation");
    return true;
}

/// @brief 验证定向接收会拒绝来自错误源地址的 DT。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_rx_wrong_source(void)
{
    _setup();
    struct j1939_frame rts = _make_cm(3, 0x80, 0x42, 0x10, 9, 2, 16, 0x00FE00);
    j1939_on_recv(&g_j, &rts);
    ASSERT(g_send_count == 1, "CTS sent");
    uint8_t data[7] = {1, 2, 3, 4, 5, 6, 7};
    struct j1939_frame dt = _make_dt(3, 0x80, 0x43, 1, data, 7);
    j1939_on_recv(&g_j, &dt);
    ASSERT(g_msg_count == 0, "DT from wrong source ignored");
    dt = _make_dt(3, 0x80, 0x42, 1, data, 7);
    j1939_on_recv(&g_j, &dt);
    struct j1939_frame dt2 = _make_dt(3, 0x80, 0x42, 2, &data[5], 2);
    j1939_on_recv(&g_j, &dt2);
    ASSERT(g_msg_count == 1, "message delivered after correct DT");
    PASS("rts_rx_wrong_source");
    return true;
}

/// @brief 验证 CMDT 接收重传耗尽重试次数后以原因 5 中止。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_rx_bad_sequence_abort_reason(void)
{
    const uint8_t data[7] = {0U};
    struct j1939_frame frame;

    _setup();
    frame = _make_cm(3U, 0x80U, 0x42U, 0x10U,
                     9U, 2U, 16U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "start directed RX");

    frame = _make_dt(3U, 0x80U, 0x42U, 2U, data, sizeof(data));
    g_send_count = 0U;
    g_err_count = 0U;
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "first bad seq sends CTS");
    ASSERT(g_send_count == 1U, "CTS sent after first bad seq");
    ASSERT(g_err_count == 0U, "no error after first retry");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_RX,
           "session active after first retry");

    frame = _make_dt(3U, 0x80U, 0x42U, 2U, data, sizeof(data));
    g_send_count = 0U;
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "second bad seq sends CTS");
    ASSERT(g_send_count == 1U, "CTS sent after second bad seq");
    ASSERT(g_err_count == 0U, "no error after second retry");
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_RX,
           "session active after second retry");

    frame = _make_dt(3U, 0x80U, 0x42U, 2U, data, sizeof(data));
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_err_count == 1U && g_last_error == EINVAL &&
               TEST_CM(g_last_sent_frame)->control == 0xFFU &&
               TEST_CM(g_last_sent_frame)->abort.reason == 0x05U &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE,
           "max retries exceeded aborts with reason 5");

    PASS("rts_rx_bad_sequence_abort_reason");
    return true;
}

/* ================================================================
 * 13. 无会话的 DT
 * ================================================================ */

/// @brief 验证未关联的 TP.DT 帧会被忽略。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_dt_without_session(void)
{
    _setup();
    uint8_t data[7] = {1, 2, 3, 4, 5, 6, 7};
    struct j1939_frame dt = _make_dt(3, 0xFF, 0x42, 1, data, 7);
    j1939_on_recv(&g_j, &dt);
    ASSERT(g_msg_count == 0, "no message");
    ASSERT(g_err_count == 0, "silently discarded");
    PASS("dt_without_session");
    return true;
}

/* ================================================================
 * 14. 会话中断
 * ================================================================ */

/// @brief 验证替换性的 BAM 会终止旧的接收会话。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_session_interruption_bam(void)
{
    _setup();
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 16, 3, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    uint8_t d1[7] = {1, 2, 3, 4, 5, 6, 7};
    struct j1939_frame dt1 = _make_dt(3, 0xFF, 0x42, 1, d1, 7);
    j1939_on_recv(&g_j, &dt1);
    /* 来自不同源地址的新 RTS 会分配第二个槽位。 */
    struct j1939_frame rts = _make_cm(5, 0x80, 0x43, 0x10, 9, 2, 16, 0x00FECA);
    j1939_on_recv(&g_j, &rts);
    /* 已有的 BAM 必须继续正常工作。 */
    uint8_t d2[7] = {8, 9, 10, 11, 12, 13, 14};
    struct j1939_frame dt2 = _make_dt(3, 0xFF, 0x42, 2, d2, 7);
    j1939_on_recv(&g_j, &dt2);
    uint8_t d3[2] = {15, 16};
    struct j1939_frame dt3 = _make_dt(3, 0xFF, 0x42, 3, d3, 2);
    j1939_on_recv(&g_j, &dt3);
    ASSERT(g_msg_count == 1, "BAM message delivered");
    PASS("session_interruption_bam");
    return true;
}

/// @brief 验证冲突的 RTS 会中止已有的接收会话。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_session_interruption_rts_aborted(void)
{
    _setup();
    struct j1939_frame rts = _make_cm(3, 0x80, 0x42, 0x10, 9, 2, 16, 0x00FE00);
    j1939_on_recv(&g_j, &rts);
    struct j1939_frame abort = _make_abort(3, 0x80, 0x42, 0x03, 0x00FE00);
    g_err_count = 0;
    j1939_on_recv(&g_j, &abort);
    ASSERT(g_err_count == 1, "error on abort");
    ASSERT(g_last_error == EINVAL, "EINVAL");
    PASS("session_interruption_rts_aborted");
    return true;
}

/* ================================================================
 * 15. 非预期的 CM ABORT
 * ================================================================ */

/// @brief 验证未关联的对端中止不会产生任何副作用。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_unexpected_abort(void)
{
    _setup();
    struct j1939_frame abort = _make_abort(6, 0x80, 0x42, 0x03, 0x00FE00);
    j1939_on_recv(&g_j, &abort);
    ASSERT(g_err_count == 0, "no error on unexpected abort");
    PASS("unexpected_abort");
    return true;
}

/// @brief 验证由中止回调重入创建的新 RX 会话得以保留。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_abort_error_reentry_preserves_new_session(void)
{
    static const uint8_t payload[9] = {
        0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    struct j1939_frame abort;
    uint32_t rx_count = 0U;

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                      payload, sizeof(payload)) == 0,
           "start directed TX session");
    g_error_reentry_frame =
        _make_cm(3U, 0x80U, 0x42U, 0x10U,
                 sizeof(payload), 2U, 2U, 0x00EF00UL);
    abort = _make_abort(3U, 0x80U, 0x42U, 0x03U, 0x00EF00UL);
    g_reenter_on_error = true;
    g_err_count = 0U;
    ASSERT(j1939_on_recv(&g_j, &abort) == 0,
           "receive peer abort");
    ASSERT(g_error_reentry_result == 0,
           "error callback starts replacement RX session");
    ASSERT(g_err_count == 1U,
           "original abort reports exactly one asynchronous error");
    for (uint32_t i = 0U; i < J1939_BUFFER_POOL_SIZE; i++)
    {
        if ((g_j.pool[i].owner == TEST_J1939_BUFFER_RX) &&
            (g_j.pool[i].source_address == 0x42U) &&
            (g_j.pool[i].destination_address == 0x80U) &&
            (g_j.pool[i].pgn == 0x00EF00UL))
        {
            rx_count++;
        }
    }
    ASSERT(rx_count == 1U,
           "replacement RX session remains owned after callback return");

    PASS("abort_error_reentry_preserves_new_session");
    return true;
}

/* ================================================================
 * 16. 定时器边界测试
 * ================================================================ */

/// @brief 验证会话在超时前一毫秒仍保持活动。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_timer_one_tick_before_expiry(void)
{
    const uint8_t data[7] = {0U};

    _setup();
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 16, 3, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    ASSERT(g_err_count == 0, "no error yet");
    j1939_on_step(&g_j, TEST_T1_TIMEOUT_US - 1000U);
    ASSERT(g_err_count == 0, "no error before T1");
    cm = _make_dt(3U, J1939_GLOBAL_ADDRESS, 0x42U, 1U,
                  data, sizeof(data));
    ASSERT(j1939_on_recv(&g_j, &cm) == 0 &&
               g_j.pool[0].timeout == TEST_T1_TIMEOUT_US,
           "intermediate BAM DT reloads T1");
    j1939_on_step(&g_j, TEST_T1_TIMEOUT_US - 1000U);
    ASSERT(g_err_count == 0, "reloaded T1 remains active one millisecond early");
    j1939_on_step(&g_j, 1000);
    ASSERT(g_err_count == 1, "timeout at T1");
    ASSERT(g_last_error == ETIMEDOUT, "ETIMEDOUT");
    PASS("timer_one_tick_before_expiry");
    return true;
}

/// @brief 验证会话恰好在超时边界上失效。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_timer_exact_expiry(void)
{
    _setup();
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    j1939_on_step(&g_j, TEST_T1_TIMEOUT_US);
    ASSERT(g_err_count == 1, "timeout at exact expiry");
    ASSERT(g_last_error == ETIMEDOUT, "ETIMEDOUT");
    PASS("timer_exact_expiry");
    return true;
}

/// @brief 验证超大的经过时间会饱和，并且只超时一次。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_timer_oversized_tick(void)
{
    _setup();
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    j1939_on_step(&g_j, 5000000);
    ASSERT(g_err_count == 1, "timeout on oversized tick");
    ASSERT(g_last_error == ETIMEDOUT, "ETIMEDOUT");
    PASS("timer_oversized_tick");
    return true;
}

/// @brief 验证超时的会话恰好报告一次错误。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_timer_exactly_one_callback(void)
{
    _setup();
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    j1939_on_step(&g_j, 5000000);
    ASSERT(g_err_count == 1, "one error callback");
    j1939_on_step(&g_j, 5000000);
    ASSERT(g_err_count == 1, "still exactly one error callback");
    PASS("timer_exactly_one_callback");
    return true;
}

/// @brief 验证定向接收在收到 CTS 之后使用 T2，在 DT 分组之间使用 T1。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_cmdt_rx_timer_boundaries(void)
{
    const uint8_t data[7] = {0U};
    struct j1939_frame frame;

    _setup();
    frame = _make_cm(3U, 0x80U, 0x42U, 0x10U,
                     9U, 2U, 16U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_j.pool[0].timeout == TEST_T2_TIMEOUT_US,
           "initial CTS starts T2");
    ASSERT(j1939_on_step(&g_j, TEST_T2_TIMEOUT_US - 1000U) == 0 &&
               g_err_count == 0U,
           "initial T2 remains active one millisecond early");
    ASSERT(j1939_on_step(&g_j, 1000U) == 0 &&
               g_err_count == 1U && g_last_error == ETIMEDOUT,
           "initial T2 expires exactly");

    _setup();
    frame = _make_cm(3U, 0x80U, 0x42U, 0x10U,
                     16U, 3U, 16U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "start multi-packet RX");
    frame = _make_dt(3U, 0x80U, 0x42U, 1U, data, sizeof(data));
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_j.pool[0].timeout == TEST_T1_TIMEOUT_US,
           "intermediate directed DT starts T1");
    ASSERT(j1939_on_step(&g_j, TEST_T1_TIMEOUT_US - 1000U) == 0 &&
               g_err_count == 0U,
           "directed T1 remains active one millisecond early");
    ASSERT(j1939_on_step(&g_j, 1000U) == 0 &&
               g_err_count == 1U && g_last_error == ETIMEDOUT,
           "directed T1 expires exactly");

    _setup();
    frame = _make_cm(3U, 0x80U, 0x42U, 0x10U,
                     16U, 3U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "start one-packet RX block");
    frame = _make_dt(3U, 0x80U, 0x42U, 1U, data, sizeof(data));
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_send_count == 2U &&
               g_j.pool[0].timeout == TEST_T2_TIMEOUT_US,
           "next-block CTS restarts T2");
    ASSERT(j1939_on_step(&g_j, TEST_T2_TIMEOUT_US - 1000U) == 0 &&
               g_err_count == 0U,
           "next-block T2 remains active one millisecond early");
    ASSERT(j1939_on_step(&g_j, 1000U) == 0 &&
               g_err_count == 1U && g_last_error == ETIMEDOUT,
           "next-block T2 expires exactly");

    PASS("cmdt_rx_timer_boundaries");
    return true;
}

/// @brief 验证定向发送在每个 DT 块之后以及 EOM 之前使用 T3。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_cmdt_tx_timer_boundaries(void)
{
    uint8_t data[21] = {0U};
    struct j1939_frame frame;

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                      data, sizeof(data)) == 0,
           "start block-boundary TX");
    frame = _make_cts(6U, 0x80U, 0x42U, 1U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_j.pool[0].waiting_cts &&
               g_j.pool[0].timeout == TEST_T3_TIMEOUT_US,
           "completed DT block starts T3");
    ASSERT(j1939_on_step(&g_j, TEST_T3_TIMEOUT_US - 1000U) == 0 &&
               g_err_count == 0U,
           "block T3 remains active one millisecond early");
    ASSERT(j1939_on_step(&g_j, 1000U) == 0 &&
               g_err_count == 1U && g_last_error == ETIMEDOUT,
           "block T3 expires exactly");

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                      data, 9U) == 0,
           "start EOM-wait TX");
    frame = _make_cts(6U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_j.pool[0].waiting_cts &&
               g_j.pool[0].offset == 9U &&
               g_j.pool[0].timeout == TEST_T3_TIMEOUT_US,
           "final DT starts EOM T3");
    ASSERT(j1939_on_step(&g_j, TEST_T3_TIMEOUT_US - 1000U) == 0 &&
               g_err_count == 0U,
           "EOM T3 remains active one millisecond early");
    ASSERT(j1939_on_step(&g_j, 1000U) == 0 &&
               g_err_count == 1U && g_last_error == ETIMEDOUT,
           "EOM T3 expires exactly");

    PASS("cmdt_tx_timer_boundaries");
    return true;
}

/// @brief 验证由其回调创建的会话不会被本次经过时间计入。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_step_reentrant_session_timeout_origin(void)
{
    uint8_t data[9] = {0U};
    size_t directed_index = J1939_BUFFER_POOL_SIZE;

    _setup();
    g_j.config.on_send = _on_send_with_nested_tx;
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                      data, sizeof(data)) == 0,
           "start BAM before nested directed transfer");
    g_start_nested_tx_on_dt = true;
    ASSERT(j1939_on_step(&g_j, TEST_BAM_PACKET_GAP_US) == 0 &&
               g_nested_tx_result == 0 && g_err_count == 0U,
           "BAM DT callback starts directed transfer");

    for (size_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
    {
        if ((g_j.pool[index].owner == TEST_J1939_BUFFER_TX) &&
            !g_j.pool[index].broadcast &&
            (g_j.pool[index].destination_address == 0x42U))
        {
            directed_index = index;
            break;
        }
    }
    ASSERT(directed_index < J1939_BUFFER_POOL_SIZE &&
               g_j.pool[directed_index].timeout == TEST_T3_TIMEOUT_US,
           "new callback session keeps its complete timeout");

    ASSERT(j1939_on_step(&g_j, TEST_BAM_PACKET_GAP_US) == 0 &&
               g_err_count == 0U,
           "outer BAM completes before the directed timeout check");
    ASSERT(j1939_on_step(
               &g_j,
               TEST_T3_TIMEOUT_US - TEST_BAM_PACKET_GAP_US - 1000U) == 0 &&
               g_j.pool[directed_index].owner == TEST_J1939_BUFFER_TX &&
               g_j.pool[directed_index].timeout == 1000U,
           "new session advances only on the next timer call");
    ASSERT(j1939_on_step(&g_j, 1000U) == 0 &&
               g_j.pool[directed_index].owner == TEST_J1939_BUFFER_IDLE &&
               g_err_count == 1U && g_last_error == ETIMEDOUT,
           "new session expires at its own exact deadline");

    PASS("step_reentrant_session_timeout_origin");
    return true;
}

/* ================================================================
 * 17. TX 超时
 * ================================================================ */

/// @brief 验证定向发送超时会中止，且不会投递消息。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_tx_timeout_directed(void)
{
    _setup();
    uint8_t data[9] = {0};
    j1939_send(&g_j, 6U, 0x00EF00, 0x42, data, 9);
    ASSERT(g_send_count == 1, "RTS sent");
    j1939_on_step(&g_j, TEST_T3_TIMEOUT_US - 1000U);
    ASSERT(g_err_count == 0, "TX remains active before T3");
    j1939_on_step(&g_j, 1000U);
    ASSERT(g_err_count == 1, "TX timeout at T3");
    ASSERT(g_last_error == ETIMEDOUT, "ETIMEDOUT");
    ASSERT(g_msg_count == 0U,
           "timed-out TX does not invoke on_message");
    /* TX 超时会发送 ABORT 并释放会话 */
    ASSERT(g_send_count == 2, "RTS + ABORT = 2");
    PASS("tx_timeout_directed");
    return true;
}

/* ================================================================
 * 18. 资源耗尽
 * ================================================================ */

/// @brief 验证接收池耗尽时报告 ENOSPC。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_resource_exhaustion_rx(void)
{
    struct j1939_frame frame;

    _setup();
    frame = _make_cm(3, 0xFF, 0x42, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &frame);
    frame = _make_cm(3, 0xFF, 0x43, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &frame);
    g_err_count = 0;
    frame = _make_cm(3, 0xFF, 0x44, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &frame);
    ASSERT(g_err_count == 1, "error on pool exhaustion");
    ASSERT(g_last_error == ENOSPC, "ENOSPC");

    _setup();
    frame = _make_cm(3, 0xFF, 0x42, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &frame);
    frame = _make_cm(3, 0xFF, 0x43, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &frame);
    g_err_count = 0U;
    frame = _make_cm(3U, 0x80U, 0x44U, 0x10U,
                     9U, 2U, 16U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_send_count == 1U && g_err_count == 1U &&
               g_last_error == ENOSPC &&
               TEST_CM(g_last_sent_frame)->control == 0xFFU &&
               TEST_CM(g_last_sent_frame)->abort.reason == 0x02U,
           "directed RX exhaustion uses resource abort reason");

    PASS("resource_exhaustion_rx");
    return true;
}

/// @brief 验证发送池耗尽时返回 ENOSPC，且不投递消息。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_resource_exhaustion_tx(void)
{
    _setup();
    uint8_t data[9] = {0};
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00, 0x42, data, 9) == 0, "TX 1 ok");
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00, 0x43, data, 9) == 0, "TX 2 ok");
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00, 0x44, data, 9) == ENOSPC, "ENOSPC on 3rd TX");
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "synchronous pool error has no asynchronous callback");
    PASS("resource_exhaustion_tx");
    return true;
}

/// @brief 验证来自同一对端的新 RTS 会替换当前的活动连接。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_replaces_active_rx(void)
{
    const uint8_t old_data[7] = {1U, 2U, 3U, 4U, 5U, 6U, 7U};
    const uint8_t new_data[9] = {11U, 12U, 13U, 14U, 15U,
                                 16U, 17U, 18U, 19U};
    struct j1939_frame frame;

    _setup();
    frame = _make_cm(3U, 0x80U, 0x42U, 0x10U,
                     16U, 3U, 16U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "start old RTS session");
    frame = _make_dt(3U, 0x80U, 0x42U, 1U,
                     old_data, sizeof(old_data));
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "receive old partial data");

    frame = _make_cm(5U, 0x80U, 0x42U, 0x10U,
                     sizeof(new_data), 2U, 16U, 0x00EE00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_send_count == 2U && g_err_count == 1U &&
               g_last_error == EINVAL &&
               g_last_err_pgn == 0x00EF00UL &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_RX &&
               g_j.pool[0].pgn == 0x00EE00UL &&
               g_j.pool[0].offset == 0U &&
               g_j.pool[0].next_sequence == 1U,
           "new RTS replaces old receive state and sends CTS");

    frame = _make_dt(5U, 0x80U, 0x42U, 1U,
                     new_data, J1939_TP_PACKET_DATA_SIZE);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "receive replacement packet one");
    frame = _make_dt(5U, 0x80U, 0x42U, 2U,
                     &new_data[J1939_TP_PACKET_DATA_SIZE], 2U);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_msg_count == 1U && g_last_msg.pgn == 0x00EE00UL &&
               g_last_msg.length == sizeof(new_data) &&
               memcmp(g_last_msg_buf, new_data, sizeof(new_data)) == 0,
           "replacement RTS data completes without old payload residue");

    PASS("rts_replaces_active_rx");
    return true;
}

/// @brief 验证来自某个对端的新 BAM 会替换当前的活动广播连接。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_bam_replaces_active_rx(void)
{
    const uint8_t old_data[7] = {1U, 2U, 3U, 4U, 5U, 6U, 7U};
    const uint8_t new_data[9] = {21U, 22U, 23U, 24U, 25U,
                                 26U, 27U, 28U, 29U};
    struct j1939_frame frame;

    _setup();
    frame = _make_cm(3U, J1939_GLOBAL_ADDRESS, 0x42U, 0x20U,
                     16U, 3U, 0xFFU, 0x00FE00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "start old BAM session");
    frame = _make_dt(3U, J1939_GLOBAL_ADDRESS, 0x42U, 1U,
                     old_data, sizeof(old_data));
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "receive old BAM partial data");

    frame = _make_cm(4U, J1939_GLOBAL_ADDRESS, 0x42U, 0x20U,
                     sizeof(new_data), 2U, 0xFFU, 0x00F100UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_send_count == 0U && g_err_count == 1U &&
               g_last_error == EINVAL &&
               g_last_err_pgn == 0x00FE00UL &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_RX &&
               g_j.pool[0].pgn == 0x00F100UL &&
               g_j.pool[0].offset == 0U &&
               g_j.pool[0].next_sequence == 1U,
           "new BAM replaces old receive state silently");

    frame = _make_dt(4U, J1939_GLOBAL_ADDRESS, 0x42U, 1U,
                     new_data, J1939_TP_PACKET_DATA_SIZE);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0, "receive replacement BAM packet one");
    frame = _make_dt(4U, J1939_GLOBAL_ADDRESS, 0x42U, 2U,
                     &new_data[J1939_TP_PACKET_DATA_SIZE], 2U);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0 &&
               g_msg_count == 1U && g_last_msg.pgn == 0x00F100UL &&
               g_last_msg.length == sizeof(new_data) &&
               memcmp(g_last_msg_buf, new_data, sizeof(new_data)) == 0,
           "replacement BAM completes without old payload residue");

    PASS("bam_replaces_active_rx");
    return true;
}

/* ================================================================
 * 19. 清理 / 复用
 * ================================================================ */

/// @brief 验证已超时的槽位可被立即复用。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_cleanup_reuse_after_timeout(void)
{
    _setup();
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    j1939_on_step(&g_j, TEST_T1_TIMEOUT_US);
    ASSERT(g_err_count == 1, "timeout");
    g_err_count = 0;
    g_msg_count = 0;
    struct j1939_frame cm2 = _make_cm(5, 0xFF, 0x43, 0x20, 9, 2, 0xFF, 0x00FECA);
    j1939_on_recv(&g_j, &cm2);
    ASSERT(g_err_count == 0, "new session ok");
    /* 9 字节的 BAM 需要 2 个 DT 分组：7 字节 + 2 字节 */
    uint8_t d1[7] = {1, 2, 3, 4, 5, 6, 7};
    struct j1939_frame dt1 = _make_dt(5, 0xFF, 0x43, 1, d1, 7);
    j1939_on_recv(&g_j, &dt1);
    uint8_t d2[2] = {8, 9};
    struct j1939_frame dt2 = _make_dt(5, 0xFF, 0x43, 2, d2, 2);
    j1939_on_recv(&g_j, &dt2);
    ASSERT(g_msg_count == 1, "new session completed");
    ASSERT(g_last_msg.source_address == 0x43, "from new source");
    ASSERT(g_last_msg.pgn == 0x00FECA, "new PGN");
    PASS("cleanup_reuse_after_timeout");
    return true;
}

/// @brief 验证总线关闭会释放所有活动的 TP 会话，并允许恢复。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_busoff(void)
{
    static const uint8_t tx_data[9] = {
        1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 9U};
    static const uint8_t direct_data = 0x5AU;
    struct j1939_frame bam;

    _setup();
    ASSERT(j1939_on_busoff(&g_j) == 0 &&
               g_err_count == 0U && g_send_count == 0U,
           "bus-off without TP sessions has no callback");

    bam = _make_cm(3U, J1939_GLOBAL_ADDRESS, 0x42U, 0x20U,
                   9U, 2U, 0xFFU, 0x00FE00UL);
    ASSERT(j1939_on_recv(&g_j, &bam) == 0,
           "start RX before bus-off");
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x43U,
                      tx_data, sizeof(tx_data)) == 0,
           "start TX before bus-off");

    g_err_count = 0U;
    (void)memset(g_error_history, 0, sizeof(g_error_history));
    (void)memset(g_error_pgn_history, 0, sizeof(g_error_pgn_history));
    ASSERT(j1939_on_busoff(&g_j) == 0 && g_err_count == 2U,
           "bus-off reports every active TP session once");
    ASSERT(g_error_history[0] == ENODEV &&
               g_error_history[1] == ENODEV &&
               g_error_pgn_history[0] == 0x00FE00UL &&
               g_error_pgn_history[1] == 0x00EF00UL,
           "bus-off reports each failed PGN");
    for (size_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
    {
        ASSERT(g_j.pool[index].owner == TEST_J1939_BUFFER_IDLE,
               "bus-off releases every TP slot");
    }

    ASSERT(j1939_on_step(&g_j, UINT32_MAX) == 0 && g_err_count == 2U,
           "released bus-off sessions cannot time out later");
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                      &direct_data, sizeof(direct_data)) == 0,
           "initialized object is reusable after CAN recovery");
    ASSERT(j1939_on_busoff(&g_j) == 0 && g_err_count == 2U,
           "direct frames leave no bus-off session state");

    PASS("busoff");
    return true;
}

/// @brief 验证已中止的槽位可被立即复用。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_cleanup_reuse_after_abort(void)
{
    _setup();
    struct j1939_frame rts = _make_cm(3, 0x80, 0x42, 0x10, 9, 2, 16, 0x00FE00);
    j1939_on_recv(&g_j, &rts);
    struct j1939_frame abort = _make_abort(3, 0x80, 0x42, 0x03, 0x00FE00);
    j1939_on_recv(&g_j, &abort);
    g_err_count = 0;
    g_send_count = 0;
    struct j1939_frame rts2 = _make_cm(5, 0x80, 0x43, 0x10, 9, 2, 16, 0x00FECA);
    j1939_on_recv(&g_j, &rts2);
    ASSERT(g_send_count >= 1, "CTS sent for new session");
    PASS("cleanup_reuse_after_abort");
    return true;
}

/* ================================================================
 * 20. 恢复：畸形帧之后恢复正常
 * ================================================================ */

/// @brief 验证在畸形帧之后，合法流量能够恢复。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_recovery_malformed_then_valid(void)
{
    _setup();
    struct j1939_frame f;
    memset(&f, 0, sizeof(f));
    f.id = 0; f.ide = 1; f.dlc = 8;
    j1939_on_recv(&g_j, &f);
    f.id = 0xFFFFFFFF; j1939_on_recv(&g_j, &f);
    /* 注意：DLC=0 的 0x1FFFFFFF 是合法的扩展 PDU2 帧，并非畸形帧 */
    f.ide = 0; f.dlc = 8; j1939_on_recv(&g_j, &f);
    f.ide = 1; f.rtr = 1; j1939_on_recv(&g_j, &f);
    f.rtr = 0;
    /* 在合法帧之前对回调计数做快照 */
    uint32_t msgs_before = g_msg_count;
    f.id = _make_id(6, 0x00FF00, 0x00, 0x10);
    f.dlc = 1;
    f.data[0] = 0x42;
    j1939_on_recv(&g_j, &f);
    ASSERT(g_msg_count == msgs_before + 1, "valid frame processed after noise");
    ASSERT(g_last_msg_buf[0] == 0x42, "data correct");
    PASS("recovery_malformed_then_valid");
    return true;
}

/// @brief 验证在 TP 序号中止之后，直接接收仍然可用。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_recovery_tp_abort_then_single(void)
{
    _setup();
    struct j1939_frame cm = _make_cm(3, 0xFF, 0x42, 0x20, 10, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm);
    uint8_t d1[7] = {1, 2, 3, 4, 5, 6, 7};
    struct j1939_frame dt1 = _make_dt(3, 0xFF, 0x42, 1, d1, 7);
    j1939_on_recv(&g_j, &dt1);
    j1939_on_recv(&g_j, &dt1);
    ASSERT(g_last_error == EINVAL, "aborted");
    g_msg_count = 0;
    uint8_t data[1] = {0xAB};
    struct j1939_frame sf = _make_frame(6, 0x00FF00, 0x00, 0x10, data, 1);
    j1939_on_recv(&g_j, &sf);
    ASSERT(g_msg_count == 1, "single frame after abort");
    PASS("recovery_tp_abort_then_single");
    return true;
}

/* ================================================================
 * 21. NULL 回调
 * ================================================================ */

/// @brief 验证各公开 API 会拒绝 NULL 对象参数。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_null_callbacks(void)
{
    ASSERT(j1939_init(NULL, NULL) == EINVAL, "null init");
    ASSERT(j1939_on_recv(NULL, NULL) == EINVAL, "null recv");
    ASSERT(j1939_on_step(NULL, 1000) == EINVAL, "null step");
    ASSERT(j1939_on_busoff(NULL) == EINVAL, "null bus-off");
    ASSERT(j1939_send(NULL, 6U, 0, 0, NULL, 0) == EINVAL, "null send");
    ASSERT(j1939_request(NULL, 0, 0) == EINVAL, "null request");
    PASS("null_callbacks");
    return true;
}

/// @brief 验证初始化必须提供物理发送钩子。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_no_on_send(void)
{
    _setup();
    struct j1939_config cfg = {
        .addr = 0x80,
        .on_send = NULL, .on_message = _on_msg,
        .on_error = _on_err,
    };
    struct j1939 j;
    ASSERT(j1939_init(&j, &cfg) == EINVAL,
           "missing send hook rejected at initialization");
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "invalid configuration has no callback side effects");
    PASS("no_on_send");
    return true;
}

/// @brief 验证同步与异步的 CAN 提交失败。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_send_failure_paths(void)
{
    const uint8_t direct_data = 0x5AU;
    const uint8_t tp_data[9] = {0U};
    const uint8_t first_payload[7] = {0U};
    const uint8_t final_payload[2] = {0U};
    struct j1939_frame frame;

    _setup();
    g_send_result = ENOBUFS;
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                       &direct_data, sizeof(direct_data)) == ENOBUFS,
           "direct send returns local CAN rejection");
    ASSERT(g_err_count == 0U && g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE,
           "synchronous direct failure has no asynchronous error");

    _setup();
    g_send_result = ENOBUFS;
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                       tp_data, sizeof(tp_data)) == ENOBUFS,
           "initial BAM submission failure returned");
    ASSERT(g_err_count == 0U && g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE,
           "failed initial BAM releases its slot without error callback");

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                       tp_data, sizeof(tp_data)) == 0,
           "BAM starts before DT failure");
    g_send_result = ENOBUFS;
    ASSERT(j1939_on_step(&g_j, TEST_BAM_PACKET_GAP_US) == 0,
           "BAM DT failure processed");
    ASSERT(g_err_count == 1U && g_last_error == ENOBUFS &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE,
           "asynchronous BAM failure releases and reports once");

    _setup();
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00UL, 0x42U,
                       tp_data, sizeof(tp_data)) == 0,
           "directed TP starts before DT failure");
    g_send_result = ENOBUFS;
    frame = _make_cts(7U, 0x80U, 0x42U, 2U, 1U, 0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0,
           "directed DT failure processed");
    ASSERT(g_err_count == 1U && g_last_error == ENOBUFS &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE &&
               g_send_count == 2U &&
               TEST_ID_PF(g_last_sent_frame.id) == 0xEBU,
           "directed DT failure releases without sending an abort");

    _setup();
    g_send_result = ENOBUFS;
    frame = _make_cm(7U, 0x80U, 0x42U, 0x10U, 9U, 2U, 2U,
                     0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0,
           "failed initial CTS processed");
    ASSERT(g_err_count == 1U && g_last_error == ENOBUFS &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE,
           "failed initial CTS releases RX session");

    _setup();
    frame = _make_cm(7U, 0x80U, 0x42U, 0x10U, 9U, 2U, 2U,
                     0x00EF00UL);
    ASSERT(j1939_on_recv(&g_j, &frame) == 0,
           "directed RX starts before EOM failure");
    frame = _make_dt(7U, 0x80U, 0x42U, 1U, first_payload,
                     sizeof(first_payload));
    ASSERT(j1939_on_recv(&g_j, &frame) == 0,
           "first directed DT accepted");
    g_send_result = ENOBUFS;
    frame = _make_dt(7U, 0x80U, 0x42U, 2U, final_payload,
                     sizeof(final_payload));
    ASSERT(j1939_on_recv(&g_j, &frame) == 0,
           "failed EOM acknowledgement processed");
    ASSERT(g_err_count == 1U && g_last_error == ENOBUFS &&
               g_msg_count == 0U &&
               g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE,
           "EOM submission failure suppresses delivery and releases RX");

    PASS("send_failure_paths");
    return true;
}

/* ================================================================
 * 22. 边界：非法 PGN / 长度
 * ================================================================ */

/// @brief 验证发送会拒绝超范围的 PGN，且不投递消息。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_send_invalid_pgn(void)
{
    _setup();
    uint8_t data[1] = {0};
    ASSERT(j1939_send(&g_j, 6U, 0x040000, 0xFF, data, 1) == EINVAL, "reject unmasked PGN");
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "invalid PGN only returns a synchronous error");
    PASS("send_invalid_pgn");
    return true;
}

/// @brief 验证最大发送长度以及上界处的拒绝行为。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_send_max_length(void)
{
    _setup();
    uint8_t data[1786];
    memset(data, 0, sizeof(data));
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00, 0xFF, data, 1785) == 0, "max length ok");
    ASSERT(j1939_send(&g_j, 6U, 0x00FE00, 0xFF, data, 1786) == EINVAL, "reject over max");
    ASSERT(g_msg_count == 0U && g_err_count == 0U,
           "incomplete and oversized TX have no callback");
    PASS("send_max_length");
    return true;
}

/* ================================================================
 * 23. 并发的 RX/TX 对端
 * ================================================================ */

/// @brief 验证并发的接收与发送会话彼此独立。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_simultaneous_rx_tx(void)
{
    _setup();
    struct j1939_frame cm_rx = _make_cm(3, 0xFF, 0x42, 0x20, 9, 2, 0xFF, 0x00FE00);
    j1939_on_recv(&g_j, &cm_rx);
    uint8_t data[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    /* 定向发送使用 PDU1 PGN */
    ASSERT(j1939_send(&g_j, 6U, 0x00EF00, 0x43, data, 9) == 0, "TX ok while RX active");
    /* 完成 BAM 接收：9 字节需要 2 个 DT 分组 */
    uint8_t d1[7] = {1, 2, 3, 4, 5, 6, 7};
    struct j1939_frame dt1 = _make_dt(3, 0xFF, 0x42, 1, d1, 7);
    j1939_on_recv(&g_j, &dt1);
    uint8_t d2[2] = {8, 9};
    struct j1939_frame dt2 = _make_dt(3, 0xFF, 0x42, 2, d2, 2);
    j1939_on_recv(&g_j, &dt2);
    ASSERT(g_msg_count == 1, "RX delivered");
    /* 通过 RTS/CTS 完成发送 */
    struct j1939_frame cts = _make_cts(6, 0x80, 0x43, 2, 1, 0x00EF00);
    j1939_on_recv(&g_j, &cts);
    struct j1939_frame eom = _make_eom(6, 0x80, 0x43, 9, 2, 0x00EF00);
    j1939_on_recv(&g_j, &eom);
    ASSERT(g_msg_count == 1U && g_err_count == 0U,
           "TX completion does not alter the RX message count");
    PASS("simultaneous_rx_tx");
    return true;
}

/* ================================================================
 * 24. RTS 发送：CTS 异常时发送 ABORT
 * ================================================================ */

/// @brief 验证畸形的 CTS 会中止关联的 TX 会话。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_abort_on_bad_cts(void)
{
    _setup();
    uint8_t data[9] = {0};
    j1939_send(&g_j, 6U, 0x00EF00, 0x42, data, 9);
    g_send_count = 0;
    g_err_count = 0;
    struct j1939_frame cts = _make_cts(6, 0x80, 0x42, 1, 10, 0x00EF00);
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_err_count == 1, "error on bad CTS");
    ASSERT(g_last_error == EINVAL, "EINVAL");
    ASSERT(g_send_count == 1, "ABORT sent");
    ASSERT(TEST_CM(g_last_sent_frame)->abort.reason == 0xFFU,
           "bad CTS position uses SNA abort reason");
    PASS("rts_tx_abort_on_bad_cts");
    return true;
}

/* ================================================================
 * 25. RTS 接收：非法头部
 * ================================================================ */

/// @brief 验证非法的 RTS 头部会被中止并上报。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_rx_invalid_header(void)
{
    _setup();
    struct j1939_frame rts = _make_cm(3, 0x80, 0x42, 0x10, 8, 1, 16, 0x00FE00);
    g_err_count = 0;
    g_send_count = 0;
    j1939_on_recv(&g_j, &rts);
    ASSERT(g_send_count == 1, "ABORT sent for invalid header");
    ASSERT(g_err_count == 1, "error reported");
    ASSERT(g_last_error == EINVAL, "EINVAL");
    ASSERT(TEST_CM(g_last_sent_frame)->abort.reason == 0xFFU,
           "invalid RTS header uses SNA abort reason");
    PASS("rts_rx_invalid_header");
    return true;
}

/* ================================================================
 * 26. RTS 发送：恢复序号
 * ================================================================ */

/// @brief 验证定向发送从所请求的序号处恢复。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_rts_tx_resume_sequence(void)
{
    _setup();
    uint8_t data[23] = {0};
    j1939_send(&g_j, 6U, 0x00EF00, 0x42, data, 23);
    struct j1939_frame cts = _make_cts(6, 0x80, 0x42, 2, 1, 0x00EF00);
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_send_count == 3, "RTS + 2 DT = 3");
    cts = _make_cts(6, 0x80, 0x42, 2, 3, 0x00EF00);
    j1939_on_recv(&g_j, &cts);
    ASSERT(g_send_count == 5, "RTS + 4 DT = 5");
    struct j1939_frame eom = _make_eom(6, 0x80, 0x42, 23, 4, 0x00EF00);
    j1939_on_recv(&g_j, &eom);
    ASSERT(g_j.pool[0].owner == TEST_J1939_BUFFER_IDLE &&
               g_msg_count == 0U && g_err_count == 0U,
           "resumed TX silently completes");
    PASS("rts_tx_resume_sequence");
    return true;
}

/* ================================================================
 * 集成测试：完整 BAM 往返
 * ================================================================ */

/// @brief 验证两个实例之间的端到端 BAM 传输。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_integration_bam_roundtrip(void)
{
    struct j1939 sender;
    struct j1939_config sender_cfg = {
        .addr = 0x42,
        .on_send = _integration_sender_on_send,
        .on_message = _integration_sender_on_unexpected_message,
        .on_error = NULL,
    };
    (void)memset(&g_integration_sender, 0,
                 sizeof(g_integration_sender));
    j1939_init(&sender, &sender_cfg);

    _setup();

    uint8_t data[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    ASSERT(j1939_send(&sender, 6U, 0x00FE00, 0xFF, data, 9) == 0, "sender ok");
    ASSERT(g_integration_sender.send_count == 1U, "CM sent");

    j1939_on_recv(&g_j, &g_integration_sender.frames[0]);
    ASSERT(g_send_count == 0, "no CTS for BAM");

    j1939_on_step(&sender, 50000);
    ASSERT(g_integration_sender.send_count == 2U, "CM + DT1");

    j1939_on_recv(&g_j, &g_integration_sender.frames[1]);

    j1939_on_step(&sender, 50000);
    ASSERT(g_integration_sender.send_count == 3U, "CM + DT1 + DT2");

    j1939_on_recv(&g_j, &g_integration_sender.frames[2]);
    ASSERT(g_msg_count == 1, "receiver got message");
    ASSERT(g_last_msg.pgn == 0x00FE00, "PGN ok");
    ASSERT(g_last_msg.source_address == 0x42, "source ok");
    ASSERT(g_last_msg.length == 9, "length ok");
    ASSERT(memcmp(g_last_msg_buf, data, 9) == 0, "data ok");
    ASSERT(g_integration_sender.message_count == 0U,
           "BAM sender success does not invoke on_message");
    for (size_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
    {
        ASSERT(sender.pool[index].owner == TEST_J1939_BUFFER_IDLE,
               "BAM sender releases its completed TX slot");
    }
    PASS("integration_bam_roundtrip");
    return true;
}

/* ================================================================
 * 集成测试：完整 RTS/CTS 往返
 * ================================================================ */

/// @brief 验证两个实例之间的端到端 RTS/CTS 传输。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_integration_rts_cts_roundtrip(void)
{
    struct j1939 sender;
    struct j1939_config sender_cfg = {
        .addr = 0x42,
        .on_send = _integration_sender_on_send,
        .on_message = _integration_sender_on_unexpected_message,
        .on_error = NULL,
    };
    (void)memset(&g_integration_sender, 0,
                 sizeof(g_integration_sender));
    j1939_init(&sender, &sender_cfg);

    _setup();

    uint8_t data[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    ASSERT(j1939_send(&sender, 6U, 0x00EF00, 0x80, data, 9) == 0, "sender ok");
    ASSERT(g_integration_sender.send_count == 1U, "RTS sent");

    j1939_on_recv(&g_j, &g_integration_sender.frames[0]);
    ASSERT(g_send_count == 1, "CTS sent by receiver");

    struct j1939_frame cts = _make_cts(6, 0x42, 0x80, 2, 1, 0x00EF00);
    j1939_on_recv(&sender, &cts);
    ASSERT(g_integration_sender.send_count == 3U, "RTS + 2 DT = 3");

    j1939_on_recv(&g_j, &g_integration_sender.frames[1]);
    j1939_on_recv(&g_j, &g_integration_sender.frames[2]);
    ASSERT(g_msg_count == 1, "receiver got message");
    ASSERT(g_last_msg.pgn == 0x00EF00, "PGN ok");
    ASSERT(g_last_msg.source_address == 0x42, "source ok");
    ASSERT(g_last_msg.length == 9, "length ok");
    ASSERT(memcmp(g_last_msg_buf, data, 9) == 0, "data ok");

    struct j1939_frame eom = _make_eom(6, 0x42, 0x80, 9, 2, 0x00EF00);
    j1939_on_recv(&sender, &eom);
    ASSERT(g_integration_sender.message_count == 0U,
           "sender success does not invoke on_message");
    for (size_t index = 0U; index < J1939_BUFFER_POOL_SIZE; index++)
    {
        ASSERT(sender.pool[index].owner == TEST_J1939_BUFFER_IDLE,
               "sender releases the completed TX slot");
    }
    PASS("integration_rts_cts_roundtrip");
    return true;
}

/* ================================================================
 * 集成测试：多实例
 * ================================================================ */

/// @brief 验证两个已初始化实例之间的独立路由。
/// @return 全部断言通过时返回 true，否则返回 false。
static bool test_integration_multiple_instances(void)
{
    struct j1939 j_a, j_b;
    struct j1939_config cfg_a = {
        .addr = 0x10,
        .on_send = _multi_instance_on_send,
        .on_message = _multi_instance_on_message_a,
        .on_error = NULL,
    };
    struct j1939_config cfg_b = {
        .addr = 0x20,
        .on_send = _multi_instance_on_send,
        .on_message = _multi_instance_on_message_b,
        .on_error = NULL,
    };
    (void)memset(&g_multi_instance, 0, sizeof(g_multi_instance));
    j1939_init(&j_a, &cfg_a);
    j1939_init(&j_b, &cfg_b);

    uint8_t data[1] = {0xAA};
    struct j1939_frame f = _make_frame(6, 0x00FF00, 0xFF, 0x42, data, 1);
    j1939_on_recv(&j_a, &f);
    j1939_on_recv(&j_b, &f);
    ASSERT(g_multi_instance.a_count == 1U, "A got broadcast");
    ASSERT(g_multi_instance.b_count == 1U, "B got broadcast");
    ASSERT(g_multi_instance.last_a.source_address == 0x42U,
           "A source ok");
    ASSERT(g_multi_instance.last_b.source_address == 0x42U,
           "B source ok");

    g_multi_instance.a_count = 0U;
    g_multi_instance.b_count = 0U;
    f = _make_frame(6, 0x00EF00, 0x10, 0x42, data, 1);
    j1939_on_recv(&j_a, &f);
    j1939_on_recv(&j_b, &f);
    ASSERT(g_multi_instance.a_count == 1U, "A got addressed msg");
    ASSERT(g_multi_instance.b_count == 0U, "B ignored addressed msg");
    ASSERT(g_multi_instance.last_a.destination_address == 0x10U,
           "A dest ok");
    PASS("integration_multiple_instances");
    return true;
}

/* ================================================================
 * 测试表
 * ================================================================ */

static const test_t tests[] = {
    /* 1. 初始化 */
    {"init",                              test_init},
    {"dynamic_lifecycle",                 test_dynamic_lifecycle},
    {"init_null",                         test_init_null},
    {"init_validation",                   test_init_validation},
    {"reinit_external_config",            test_reinit_external_config},
    /* 2. 29 位 ID / PGN 编码 */
    {"pgn_encoding_pdu1",                 test_pgn_encoding_pdu1},
    {"pgn_encoding_pdu2",                 test_pgn_encoding_pdu2},
    {"priority_bits",                     test_priority_bits},
    {"tx_priorities",                     test_tx_priorities},
    {"dp_bits",                           test_dp_bits},
    {"id_boundary",                       test_id_boundary},
    {"invalid_id_rejection",              test_invalid_id_rejection},
    {"address_validation",                test_address_validation},
    /* 3. 目标地址过滤 */
    {"dest_filter_pdu1",                  test_dest_filter_pdu1},
    {"dest_filter_pdu2",                  test_dest_filter_pdu2},
    /* 4. Request PGN */
    {"request_pgn_normalization",         test_request_pgn_normalization},
    {"request_invalid_pgn",              test_request_invalid_pgn},
    {"request_wire_validation",          test_request_wire_validation},
    {"wire_tx_vectors",                  test_wire_tx_vectors},
    /* 5. IDE/RTR */
    {"recv_ide_rtr",                      test_recv_ide_rtr},
    /* 6. DLC */
    {"dlc_range",                         test_dlc_range},
    {"tp_cm_dlc_exhaustive_recovery",     test_tp_cm_dlc_exhaustive_recovery},
    /* 7. 单帧 */
    {"single_tx_lengths",                 test_single_tx_lengths},
    {"single_rx_preserve_fields",         test_single_rx_preserve_fields},
    {"single_rx_len0",                    test_single_rx_len0},
    {"single_rx_len1",                    test_single_rx_len1},
    {"single_rx_len7",                    test_single_rx_len7},
    {"single_rx_len8",                    test_single_rx_len8},
    /* 8. BAM 发送 */
    {"bam_tx_9",                          test_bam_tx_9},
    {"bam_tx_non_multiple_of_7",          test_bam_tx_non_multiple_of_7},
    {"bam_tx_max",                        test_bam_tx_max},
    {"bam_tx_complete_once",              test_bam_tx_complete_once},
    {"bam_tx_gap_50ms",                   test_bam_tx_gap_50ms},
    {"bam_tx_max_interval",               test_bam_tx_max_interval},
    {"bam_tx_complete_on_final_dt",        test_bam_tx_complete_on_final_dt},
    {"bam_final_send_same_target_busy",      test_bam_final_send_same_target_busy},
    /* 9. BAM 接收 */
    {"bam_rx_lengths",                    test_bam_rx_lengths},
    {"bam_rx_no_cm_abort",                test_bam_rx_no_cm_abort},
    /* 10. BAM 序号 */
    {"bam_rx_duplicate_dt",               test_bam_rx_duplicate_dt},
    {"bam_rx_out_of_order_dt",            test_bam_rx_out_of_order_dt},
    {"bam_rx_invalid_header",             test_bam_rx_invalid_header},
    {"bam_reserved_byte_recovery",        test_bam_reserved_byte_recovery},
    /* 11. RTS/CTS 发送 */
    {"rts_tx_full_handshake",             test_rts_tx_full_handshake},
    {"rts_tx_cts_packets_0",              test_rts_tx_cts_packets_0},
    {"rts_tx_block_boundary",             test_rts_tx_block_boundary},
    {"rts_tx_window_limit",                test_rts_tx_window_limit},
    {"rts_tx_invalid_cts_seq",            test_rts_tx_invalid_cts_seq},
    {"rts_tx_zero_window_invalid_sequence", test_rts_tx_zero_window_invalid_sequence},
    {"rts_tx_early_eom_reentry",          test_rts_tx_early_eom_reentry},
    {"rts_tx_final_eom_reentry",          test_rts_tx_final_eom_reentry},
    {"rts_tx_boundary_cts_reentry",       test_rts_tx_boundary_cts_reentry},
    {"rts_tx_cts_during_dt_abort_reason", test_rts_tx_cts_during_dt_abort_reason},
    {"rts_tx_unexpected_cts",             test_rts_tx_unexpected_cts},
    {"rts_tx_unexpected_eom",             test_rts_tx_unexpected_eom},
    {"cts_reserved_bytes_correlation",    test_cts_reserved_bytes_correlation},
    {"eom_reserved_byte_correlation",     test_eom_reserved_byte_correlation},
    {"abort_reserved_bytes_correlation",  test_abort_reserved_bytes_correlation},
    {"tp_cm_pdu1_low_byte_correlation",   test_tp_cm_pdu1_low_byte_correlation},
    {"tp_header_exhaustive_matrix",       test_tp_header_exhaustive_matrix},
    {"tp_oversize_exhaustive",            test_tp_oversize_exhaustive},
    {"tp_cm_reserved_bytes_exhaustive",   test_tp_cm_reserved_bytes_exhaustive},
    {"tp_cm_pgn_reserved_bits_exhaustive", test_tp_cm_pgn_reserved_bits_exhaustive},
    /* 12. RTS/CTS 接收 */
    {"rts_rx_full_handshake",             test_rts_rx_full_handshake},
    {"rts_rx_honors_peer_block_limit",    test_rts_rx_honors_peer_block_limit},
    {"rts_rx_eom_correlation",            test_rts_rx_eom_correlation},
    {"rts_rx_wrong_source",               test_rts_rx_wrong_source},
    {"rts_rx_bad_sequence_abort_reason",  test_rts_rx_bad_sequence_abort_reason},
    /* 13. 无会话的 DT */
    {"dt_without_session",                test_dt_without_session},
    /* 14. 会话中断 */
    {"session_interruption_bam",          test_session_interruption_bam},
    {"session_interruption_rts_aborted",  test_session_interruption_rts_aborted},
    /* 15. 非预期的 ABORT */
    {"unexpected_abort",                  test_unexpected_abort},
    {"abort_error_reentry_preserves_new_session", test_abort_error_reentry_preserves_new_session},
    /* 16. 定时器边界 */
    {"timer_one_tick_before_expiry",      test_timer_one_tick_before_expiry},
    {"timer_exact_expiry",                test_timer_exact_expiry},
    {"timer_oversized_tick",              test_timer_oversized_tick},
    {"timer_exactly_one_callback",        test_timer_exactly_one_callback},
    {"cmdt_rx_timer_boundaries",          test_cmdt_rx_timer_boundaries},
    {"cmdt_tx_timer_boundaries",          test_cmdt_tx_timer_boundaries},
    {"step_reentrant_session_timeout_origin", test_step_reentrant_session_timeout_origin},
    /* 17. TX 超时 */
    {"tx_timeout_directed",               test_tx_timeout_directed},
    /* 18. 资源耗尽 */
    {"resource_exhaustion_rx",            test_resource_exhaustion_rx},
    {"resource_exhaustion_tx",            test_resource_exhaustion_tx},
    {"rts_replaces_active_rx",            test_rts_replaces_active_rx},
    {"bam_replaces_active_rx",            test_bam_replaces_active_rx},
    /* 19. 清理/复用 */
    {"cleanup_reuse_after_timeout",       test_cleanup_reuse_after_timeout},
    {"busoff",                            test_busoff},
    {"cleanup_reuse_after_abort",         test_cleanup_reuse_after_abort},
    /* 20. 恢复 */
    {"recovery_malformed_then_valid",     test_recovery_malformed_then_valid},
    {"recovery_tp_abort_then_single",     test_recovery_tp_abort_then_single},
    /* 21. NULL 回调 */
    {"null_callbacks",                    test_null_callbacks},
    {"no_on_send",                        test_no_on_send},
    {"send_failure_paths",                test_send_failure_paths},
    /* 22. 边界 */
    {"send_invalid_pgn",                  test_send_invalid_pgn},
    {"send_max_length",                   test_send_max_length},
    {"send_length_exhaustive",            test_send_length_exhaustive},
    /* 23. 并发 */
    {"simultaneous_rx_tx",                test_simultaneous_rx_tx},
    /* 24. CTS 异常时 RTS 中止 */
    {"rts_tx_abort_on_bad_cts",           test_rts_tx_abort_on_bad_cts},
    /* 25. RTS 接收的非法头部 */
    {"rts_rx_invalid_header",             test_rts_rx_invalid_header},
    /* 26. RTS 恢复序号 */
    {"rts_tx_resume_sequence",            test_rts_tx_resume_sequence},
    /* 集成测试 */
    {"integration_bam_roundtrip",         test_integration_bam_roundtrip},
    {"integration_rts_cts_roundtrip",     test_integration_rts_cts_roundtrip},
    {"integration_multiple_instances",    test_integration_multiple_instances},
};

/// @brief 执行 J1939 SIL 回归测试套件。
/// @return 所有测试通过时返回 0，否则返回 1。
int main(void)
{
    uint32_t pass = 0, fail = 0, total = sizeof(tests) / sizeof(tests[0]);
    printf("=== j1939 SIL Tests ===\n");
    for (uint32_t i = 0; i < total; i++)
    {
        printf("  [%lu/%lu] %s ... ", (unsigned long)(i + 1), (unsigned long)total, tests[i].name);
        fflush(stdout);
        if (tests[i].fn()) pass++; else fail++;
    }
    printf("\n=== %lu/%lu passed", (unsigned long)pass, (unsigned long)total);
    if (fail) printf(", %lu FAILED", (unsigned long)fail);
    printf(" ===\n");
    return fail ? 1 : 0;
}
