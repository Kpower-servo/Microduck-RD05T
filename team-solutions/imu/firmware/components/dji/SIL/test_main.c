/// @file  test_main.c
/// @brief DJI 协议 SIL 测试。
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "compat.h"
#include "base.h"
#include "dji.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while(0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

#pragma pack(push, 1)

struct dji_test_frame_prefix_view
{
    uint8_t sof;
    uint16_t version_length;
    uint8_t crc8;
};

struct dji_test_frame_envelope_view
{
    struct dji_test_frame_prefix_view prefix;
    uint8_t type_reserved;
};

struct dji_test_frame_view
{
    struct dji_test_frame_prefix_view prefix;
    uint8_t type_reserved;
    uint32_t keep;
    uint16_t cmd;
    uint16_t seq;
    uint8_t data[];
};

struct dji_test_frame_crc_view
{
    uint16_t crc16;
};

#pragma pack(pop)

_Static_assert(sizeof(struct dji_test_frame_prefix_view) == 4U,
               "DJI test prefix view size mismatch");
_Static_assert(offsetof(struct dji_test_frame_prefix_view, version_length) == 1U,
               "DJI test version/length offset mismatch");
_Static_assert(offsetof(struct dji_test_frame_prefix_view, crc8) == 3U,
               "DJI test CRC8 offset mismatch");
_Static_assert(sizeof(struct dji_test_frame_envelope_view) == 5U,
               "DJI test envelope view size mismatch");
_Static_assert(offsetof(struct dji_test_frame_envelope_view, type_reserved) ==
                   4U,
               "DJI test envelope type offset mismatch");
_Static_assert(sizeof(struct dji_test_frame_view) == 13U,
               "DJI test frame view size mismatch");
_Static_assert(offsetof(struct dji_test_frame_view, type_reserved) == 4U,
               "DJI test type/reserved offset mismatch");
_Static_assert(offsetof(struct dji_test_frame_view, keep) == 5U,
               "DJI test keep offset mismatch");
_Static_assert(offsetof(struct dji_test_frame_view, cmd) == 9U,
               "DJI test command offset mismatch");
_Static_assert(offsetof(struct dji_test_frame_view, seq) == 11U,
               "DJI test sequence offset mismatch");
_Static_assert(offsetof(struct dji_test_frame_view, data) == 13U,
               "DJI test payload offset mismatch");
_Static_assert(sizeof(struct dji_test_frame_crc_view) == 2U,
               "DJI test CRC16 view size mismatch");

static struct dji g_dji;
static uint32_t g_msg_count;
static uint32_t g_send_count;
static uint16_t g_last_cmd;
static uint16_t g_last_len;
static uint8_t g_last_data[DJI_BUFFER_SIZE];
static uint8_t g_last_tx[DJI_BUFFER_SIZE];
static uint32_t g_last_tx_len;
static dji_t g_last_self;
static bool g_echo_on_message;
static error_t g_message_echo_result;

/// @brief 计算独立的测试用 CRC-8。
/// @param data CRC 输入字节。
/// @param length 需要处理的字节数。
/// @return 计算得到的 8 位 CRC 值。
static uint8_t _crc8(const uint8_t *data, uint32_t length)
{
    uint8_t crc = 0U;
    while (length-- > 0U)
    {
        crc ^= *data++;
        for (uint8_t bit = 0U; bit < 8U; bit++)
        {
            crc = (crc & 1U) ? (uint8_t)((crc >> 1U) ^ 0x8CU) : (uint8_t)(crc >> 1U);
        }
    }
    return crc;
}

/// @brief 计算独立的测试用 CRC-16。
/// @param data CRC 输入字节。
/// @param length 需要处理的字节数。
/// @return 计算得到的 16 位 CRC 值。
static uint16_t _crc16(const uint8_t *data, uint32_t length)
{
    uint16_t crc = 0U;
    while (length-- > 0U)
    {
        crc ^= *data++;
        for (uint8_t bit = 0U; bit < 8U; bit++)
        {
            crc = (crc & 1U) ? (uint16_t)((crc >> 1U) ^ 0xA001U) : (uint16_t)(crc >> 1U);
        }
    }
    return crc;
}

/// @brief 在调用方持有的测试存储中构造一个合法的请求帧。
/// @param frame [out] 调用方持有的帧缓冲区。
/// @param keep 32 位 keep/关联值。
/// @param cmd 16 位命令。
/// @param seq 16 位序列号。
/// @param payload 负载字节（当 payload_length 为 0 时允许为 NULL）。
/// @param payload_length 负载长度，单位字节。
/// @return 帧的总长度，单位字节。
static uint32_t _build_request(uint8_t *frame,
                               uint32_t keep,
                               uint16_t cmd,
                               uint16_t seq,
                               const uint8_t *payload,
                               uint16_t payload_length)
{
    struct dji_test_frame_view *view =
        (struct dji_test_frame_view *)(void *)frame;
    struct dji_test_frame_crc_view *trailer;
    const uint16_t total = (uint16_t)(sizeof(*view) + payload_length +
                                      sizeof(*trailer));
    uint16_t raw_version_length = 0U;
    uint16_t crc;
    uint8_t raw_type_reserved = 0U;

    (void)memset(frame, 0, total);
    view->prefix.sof = DJI_SOFT;
    U16_SET_FIELD(raw_version_length, 0U, 3U, DJI_VERSION);
    U16_SET_FIELD(raw_version_length, 3U, 13U, total);
    view->prefix.version_length = raw_version_length;
    U8_SET_FIELD(raw_type_reserved, 0U, 1U, 0U);
    view->type_reserved = raw_type_reserved;
    view->prefix.crc8 = _crc8(frame,
        offsetof(struct dji_test_frame_prefix_view, crc8));
    view->keep = CPU_TO_LE32(keep);
    view->cmd = CPU_TO_LE16(cmd);
    view->seq = CPU_TO_LE16(seq);
    if (payload_length > 0U)
    {
        (void)memcpy(view->data, payload, payload_length);
    }
    crc = _crc16(frame, total - sizeof(*trailer));
    trailer = (struct dji_test_frame_crc_view *)(void *)
        &view->data[payload_length];
    trailer->crc16 = CPU_TO_LE16(crc);
    return total;
}

/// @brief 记录已发送的字节。
/// @param self 协议对象（未使用）。
/// @param data 已发送的字节。
/// @param length 已发送的长度。
static void _on_send(dji_t self, const uint8_t *data, uint32_t length)
{
    (void)self;
    g_send_count++;
    g_last_tx_len = length;
    if (length <= sizeof(g_last_tx))
    {
        (void)memcpy(g_last_tx, data, length);
    }
}

/// @brief 记录一条消息，并可选择发送一个合规的嵌套应答。
/// @param self 协议对象。
/// @param message 收到的消息（借用，仅在本次调用期间有效）。
static void _on_msg(dji_t self, const struct dji_message * message)
{
    g_last_self = self;
    g_msg_count++;
    g_last_cmd = message->cmd;
    g_last_len = message->len;
    if (message->len > 0U)
    {
        (void)memcpy(g_last_data, message->data, message->len);
    }
    if (g_echo_on_message)
    {
        g_echo_on_message = false;
        g_message_echo_result = dji_echo(self, NULL, 0U);
    }
}

/// @brief 复位测试状态并初始化共享协议对象。
/// @param timeout 接收超时时间，单位微秒。
static void _setup(uint32_t timeout)
{
    struct dji_config config = {
        .timeout = timeout,
        .on_send = _on_send,
        .on_message = _on_msg,
    };

    g_msg_count = 0U;
    g_send_count = 0U;
    g_last_cmd = 0U;
    g_last_len = 0U;
    g_last_tx_len = 0U;
    g_last_self = NULL;
    g_echo_on_message = false;
    g_message_echo_result = ENODEV;
    (void)memset(g_last_data, 0, sizeof(g_last_data));
    (void)memset(g_last_tx, 0, sizeof(g_last_tx));
    (void)dji_init(&g_dji, &config);
}

/// @brief 验证协议对象的动态分配与删除。
/// @return 通过时返回 true。
static bool test_create_delete(void)
{
    const struct dji_config config = {
        .timeout = 9U,
        .on_send = _on_send,
        .on_message = _on_msg,
    };
    dji_t object = dji_create(&config);

    ASSERT(object != NULL, "create succeeds");
    ASSERT(object->timeout == config.timeout,
           "created object is initialized from config");
    ASSERT(dji_create(NULL) == NULL, "initialization failure returns NULL");
    ASSERT(dji_delete(NULL) == EINVAL, "NULL owner rejected");
    ASSERT(dji_delete(&object) == 0, "delete succeeds");
    ASSERT(object == NULL, "delete clears owned pointer");
    ASSERT(dji_delete(&object) == EINVAL, "NULL object rejected");

    PASS("create_delete");
    return true;
}

/// @brief 验证独立的黄金帧与 CRC 测试向量。
/// @return 通过时返回 true。
static bool test_golden_frame(void)
{
    static const uint8_t frame[] = {
        0xCCU, 0x00U, 0x12U, 0xC9U, 0x00U, 0x78U, 0x56U, 0x34U, 0x12U,
        0x56U, 0x34U, 0x9AU, 0x78U, 0x01U, 0x02U, 0x03U, 0xBCU, 0x08U};

    _setup(0U);
    ASSERT(_crc8((const uint8_t *)"123456789", 9U) == 0xA1U, "independent CRC8 vector");
    ASSERT(_crc16((const uint8_t *)"123456789", 9U) == 0xBB3DU, "independent CRC16 vector");
    ASSERT(dji_on_recv(&g_dji, frame, sizeof(frame)) == 0, "receive golden frame");
    ASSERT(g_msg_count == 1U, "one message");
    ASSERT(g_last_cmd == 0x3456U, "little-endian command");
    ASSERT(g_last_len == 3U, "payload length");
    ASSERT(memcmp(g_last_data, (uint8_t[]){1U, 2U, 3U}, 3U) == 0, "payload");
    ASSERT(g_dji.keep == 0x12345678UL && g_dji.seq == 0x789AU, "wire metadata");

    PASS("golden_frame");
    return true;
}

/// @brief 验证在每一个分帧边界上的投递行为。
/// @return 通过时返回 true。
static bool test_split_boundary(void)
{
    uint8_t frame[32];
    const uint8_t payload[3] = {1U, 2U, 3U};
    const uint32_t length = _build_request(frame, 1U, 2U, 3U, payload, sizeof(payload));

    for (uint32_t split = 1U; split < length; split++)
    {
        _setup(0U);
        ASSERT(dji_on_recv(&g_dji, frame, split) == 0, "first fragment");
        ASSERT(g_msg_count == 0U, "fragment not delivered");
        ASSERT(dji_on_recv(&g_dji, &frame[split], length - split) == 0, "second fragment");
        ASSERT(g_msg_count == 1U, "split frame delivered once");
    }

    PASS("split_boundary");
    return true;
}

/// @brief 验证连续帧拼接的解析能力以及噪声之后的恢复能力。
/// @return 通过时返回 true。
static bool test_recovery_boundary(void)
{
    uint8_t valid[32];
    uint8_t stream[80];
    const uint8_t payload = 0x5AU;
    const uint32_t length = _build_request(valid, 4U, 5U, 6U, &payload, 1U);

    (void)memset(stream, 0xA5, sizeof(stream));
    (void)memcpy(&stream[5], valid, length);
    (void)memcpy(&stream[5U + length], valid, length);
    stream[5U + length - 1U] ^= 1U;
    (void)memcpy(&stream[5U + (2U * length)], valid, length);

    _setup(0U);
    ASSERT(dji_on_recv(&g_dji, stream, 5U + (3U * length)) == 0, "stream receive");
    ASSERT(g_msg_count == 2U, "valid-invalid-valid recovery");

    PASS("recovery_boundary");
    return true;
}

/// @brief 验证超时清理以及超长主机输入的处理。
/// @return 通过时返回 true。
static bool test_timeout_boundary(void)
{
    uint8_t frame[32];
    uint8_t stream[320];
    const uint8_t payload[2] = {7U, 8U};
    const uint32_t length = _build_request(frame, 1U, 2U, 3U, payload, sizeof(payload));

    _setup(5U);
    ASSERT(dji_on_recv(&g_dji, frame, 8U) == 0, "partial frame");
    ASSERT(dji_on_step(&g_dji, 4U) == 0 && g_dji.index > 0U, "before timeout");
    ASSERT(dji_on_step(&g_dji, 1U) == 0 && g_dji.index == 0U, "exact timeout clears partial");
    ASSERT(dji_on_recv(&g_dji, frame, length) == 0, "valid after timeout");
    ASSERT(g_msg_count == 1U, "recovered after timeout");

    _setup(0U);
    (void)memset(stream, 0xAA, 300U);
    (void)memcpy(&stream[300], frame, length);
    ASSERT(dji_on_recv(&g_dji, stream, 300U + length) == 0, "oversized chunk accepted incrementally");
    ASSERT(g_msg_count == 1U, "valid tail recovered from oversized chunk");

    PASS("timeout_boundary");
    return true;
}

/// @brief 验证最大请求负载与紧凑打包的应答编码。
/// @return 通过时返回 true。
static bool test_echo_boundary(void)
{
    uint8_t frame[DJI_BUFFER_SIZE];
    uint8_t payload[DJI_BUFFER_SIZE - 15U];
    const uint8_t reply[2] = {9U, 8U};
    const struct dji_test_frame_view *response;
    const struct dji_test_frame_crc_view *response_trailer;
    uint32_t length;

    for (uint32_t i = 0U; i < sizeof(payload); i++)
    {
        payload[i] = (uint8_t)i;
    }
    length = _build_request(frame, 0x11223344UL, 0x5566U, 0x7788U,
                            payload, sizeof(payload));
    ASSERT(length == DJI_BUFFER_SIZE, "maximum frame fills buffer exactly");

    _setup(0U);
    ASSERT(dji_on_recv(&g_dji, frame, length) == 0, "maximum frame receive");
    ASSERT(g_msg_count == 1U && g_last_len == sizeof(payload), "maximum payload delivered");
    ASSERT(dji_echo(&g_dji, reply, sizeof(reply)) == 0, "echo");
    ASSERT(g_send_count == 1U && g_last_tx_len == 17U, "echo total length");
    response = (const struct dji_test_frame_view *)(const void *)g_last_tx;
    response_trailer = (const struct dji_test_frame_crc_view *)(const void *)
        &response->data[sizeof(reply)];
    ASSERT(U8_GET_FIELD(response->type_reserved, 0U, 1U) == 1U,
           "response type bit");
    ASSERT(LE32_TO_CPU(response->keep) == 0x11223344UL,
           "keep little-endian");
    ASSERT(LE16_TO_CPU(response->cmd) == 0x5566U,
           "command little-endian");
    ASSERT(LE16_TO_CPU(response->seq) == 0x7788U,
           "sequence little-endian");
    ASSERT(memcmp(response->data, reply, sizeof(reply)) == 0,
           "reply payload");
    ASSERT(LE16_TO_CPU(response_trailer->crc16) ==
               _crc16(g_last_tx, g_last_tx_len - sizeof(*response_trailer)),
           "echo CRC16");

    PASS("echo_boundary");
    return true;
}

/// @brief 验证公开接口对 NULL 参数的约定。
/// @return 通过时返回 true。
static bool test_null_error(void)
{
    ASSERT(dji_init(NULL, NULL) == EINVAL, "null init");
    ASSERT(dji_on_recv(NULL, NULL, 0U) == EINVAL, "null recv");
    ASSERT(dji_on_step(NULL, 1U) == EINVAL, "null step");
    ASSERT(dji_echo(NULL, NULL, 0U) == EINVAL, "null echo");
    PASS("null_error");
    return true;
}

/// @brief 使用外部配置重新初始化时清除此前的运行时状态。
/// @return 通过时返回 true。
static bool test_init_reinit(void)
{
    struct dji_config replacement = {
        .timeout = 2U,
        .on_send = _on_send,
        .on_message = _on_msg,
    };
    uint8_t frame[32];
    const uint8_t payload = 0x5AU;
    const uint32_t length =
        _build_request(frame, 1U, 2U, 3U, &payload, sizeof(payload));

    _setup(7U);
    ASSERT(dji_on_recv(&g_dji, frame, 5U) == 0 && g_dji.index == 5U,
           "first configuration owns partial runtime state");
    ASSERT(dji_init(&g_dji, &replacement) == 0,
           "external configuration may reinitialize an existing object");
    ASSERT(g_dji.timeout == 2U && g_dji.config.timeout == 2U &&
               g_dji.config.on_send == _on_send &&
               g_dji.config.on_message == _on_msg && g_dji.index == 0U &&
               g_dji.timeout_count == 0U && !g_dji.has_request,
           "reinitialization installs new configuration and clears old state");
    ASSERT(dji_on_recv(&g_dji, frame, length) == 0 && g_msg_count == 1U,
           "reinitialized parser is immediately operational");

    PASS("init_reinit");
    return true;
}

/// @brief 在改变应答关联状态之前拒绝 CRC/版本/类型错误。
/// @return 通过时返回 true。
static bool test_validate_order(void)
{
    uint8_t baseline[32];
    uint8_t invalid[32];
    uint8_t recovery[32];
    struct dji_test_frame_view *invalid_frame =
        (struct dji_test_frame_view *)(void *)invalid;
    struct dji_test_frame_crc_view *invalid_trailer;
    const uint8_t payload = 0xA5U;
    const uint32_t baseline_len =
        _build_request(baseline, 0x11223344UL, 0x5566U, 0x7788U,
                       &payload, 1U);
    const uint32_t recovery_len =
        _build_request(recovery, 0x89ABCDEFUL, 0x1234U, 0x4321U,
                       &payload, 1U);

    _setup(2U);
    ASSERT(dji_on_recv(&g_dji, baseline, baseline_len) == 0,
           "baseline request");
    ASSERT(g_msg_count == 1U, "baseline delivered");

    (void)memcpy(invalid, recovery, recovery_len);
    invalid_frame->prefix.crc8 ^= 0x01U;
    ASSERT(dji_on_recv(&g_dji, invalid, recovery_len) == 0,
           "bad CRC8 discarded");

    (void)memcpy(invalid, recovery, recovery_len);
    {
        uint16_t raw_version_length = invalid_frame->prefix.version_length;

        U16_SET_FIELD(raw_version_length, 0U, 3U, 1U);
        invalid_frame->prefix.version_length = raw_version_length;
    }
    invalid_frame->prefix.crc8 = _crc8(
        invalid, offsetof(struct dji_test_frame_prefix_view, crc8));
    invalid_trailer = (struct dji_test_frame_crc_view *)(void *)
        &invalid_frame->data[recovery_len - sizeof(*invalid_frame) -
                             sizeof(*invalid_trailer)];
    invalid_trailer->crc16 = CPU_TO_LE16(
        _crc16(invalid, recovery_len - sizeof(*invalid_trailer)));
    ASSERT(dji_on_recv(&g_dji, invalid, recovery_len) == 0,
           "unsupported version discarded");

    (void)memcpy(invalid, recovery, recovery_len);
    {
        uint8_t raw_type_reserved = invalid_frame->type_reserved;

        U8_SET_FIELD(raw_type_reserved, 0U, 1U, 1U);
        invalid_frame->type_reserved = raw_type_reserved;
    }
    invalid_trailer->crc16 = CPU_TO_LE16(
        _crc16(invalid, recovery_len - sizeof(*invalid_trailer)));
    ASSERT(dji_on_recv(&g_dji, invalid, recovery_len) == 0,
           "response input discarded");

    (void)memcpy(invalid, recovery, recovery_len);
    invalid_trailer->crc16 ^= CPU_TO_LE16(0x0100U);
    ASSERT(dji_on_recv(&g_dji, invalid, recovery_len) == 0,
           "bad CRC16 discarded");

    ASSERT(g_msg_count == 1U, "invalid frames have no callback effect");
    ASSERT(g_dji.keep == 0x11223344UL && g_dji.cmd == 0x5566U &&
           g_dji.seq == 0x7788U,
           "invalid frames preserve echo correlation");
    ASSERT(dji_on_recv(&g_dji, recovery, recovery_len) == 0,
           "valid frame after malformed frames");
    ASSERT(g_msg_count == 2U && g_dji.keep == 0x89ABCDEFUL &&
           g_dji.cmd == 0x1234U && g_dji.seq == 0x4321U,
           "parser recovers and commits only valid metadata");

    PASS("validate_order");
    return true;
}

/// @brief 穷举所有非零的保留头组合，并验证恢复能力。
/// @return 通过时返回 true。
static bool test_reserved_boundary(void)
{
    uint8_t invalid[32];
    uint8_t valid[32];
    struct dji_test_frame_view *invalid_frame =
        (struct dji_test_frame_view *)(void *)invalid;
    struct dji_test_frame_crc_view *invalid_trailer;
    const uint8_t payload = 0xA5U;
    const uint32_t length =
        _build_request(valid, 0x11223344UL, 0x5566U, 0x7788U,
                       &payload, sizeof(payload));

    for (uint32_t reserved = 1U; reserved <= 0x7FU; reserved++)
    {
        _setup(1U);
        (void)memcpy(invalid, valid, length);
        {
            uint8_t raw_type_reserved = invalid_frame->type_reserved;

            U8_SET_FIELD(raw_type_reserved, 1U, 7U, reserved);
            invalid_frame->type_reserved = raw_type_reserved;
        }
        invalid_trailer = (struct dji_test_frame_crc_view *)(void *)
            &invalid_frame->data[length - sizeof(*invalid_frame) -
                                 sizeof(*invalid_trailer)];
        invalid_trailer->crc16 = CPU_TO_LE16(
            _crc16(invalid, length - sizeof(*invalid_trailer)));
        ASSERT(dji_on_recv(&g_dji, invalid, length) == 0,
               "every nonzero reserved combination is handled");
        ASSERT(g_msg_count == 0U && !g_dji.has_request &&
                   dji_echo(&g_dji, NULL, 0U) == ENODEV &&
                   g_send_count == 0U,
               "reserved combinations have no callback or correlation effect");
        ASSERT(dji_on_recv(&g_dji, valid, length) == 0 &&
                   g_msg_count == 1U && g_dji.has_request,
               "valid frame recovers after every reserved combination");
    }

    PASS("reserved_boundary");
    return true;
}

/// @brief 从一个看似合理但不完整的伪头之后恢复出完整帧。
/// @return 通过时返回 true。
static bool test_resync_boundary(void)
{
    uint8_t stream[64] = {0};
    uint8_t valid[32];
    struct dji_test_frame_envelope_view *false_envelope =
        (struct dji_test_frame_envelope_view *)(void *)stream;
    uint16_t raw_version_length = 0U;
    uint8_t raw_type_reserved = 0U;
    const uint8_t payload = 0x5AU;
    const uint32_t valid_length =
        _build_request(valid, 1U, 2U, 3U, &payload, sizeof(payload));

    false_envelope->prefix.sof = DJI_SOFT;
    U16_SET_FIELD(raw_version_length, 3U, 13U, 60U);
    false_envelope->prefix.version_length = raw_version_length;
    U8_SET_FIELD(raw_type_reserved, 0U, 1U, 0U);
    false_envelope->type_reserved = raw_type_reserved;
    false_envelope->prefix.crc8 = _crc8(
        (const uint8_t *)(const void *)false_envelope,
        offsetof(struct dji_test_frame_prefix_view, crc8));
    (void)memcpy(&stream[sizeof(*false_envelope)], valid, valid_length);

    _setup(1U);
    ASSERT(dji_on_recv(&g_dji, stream,
                       valid_length + sizeof(*false_envelope)) == 0 &&
               g_msg_count == 0U,
           "normal receive preserves the earliest plausible partial frame");
    ASSERT(dji_on_step(&g_dji, 1U) == 0 && g_msg_count == 1U &&
               g_dji.index == 0U && g_dji.has_request,
           "timeout resynchronization delivers the complete trailing frame");

    PASS("resync_boundary");
    return true;
}

/// @brief 使零长度输入保持无副作用，并跳过已知非法的不完整头。
/// @return 通过时返回 true。
static bool test_guard_boundary(void)
{
    uint8_t valid[32];
    uint8_t stream[64] = {0};
    struct dji_test_frame_prefix_view *false_prefix =
        (struct dji_test_frame_prefix_view *)(void *)stream;
    struct dji_test_frame_envelope_view *false_envelope =
        (struct dji_test_frame_envelope_view *)(void *)stream;
    uint16_t raw_version_length = 0U;
    uint8_t raw_type_reserved = 0U;
    const uint8_t payload = 0xA5U;
    const uint32_t valid_length =
        _build_request(valid, 1U, 2U, 3U, &payload, sizeof(payload));

    _setup(5U);
    ASSERT(dji_on_recv(&g_dji, valid, sizeof(*false_prefix)) == 0 &&
               g_dji.index == sizeof(*false_prefix) && g_dji.timeout_count == 5U,
           "partial prefix starts its timeout");
    ASSERT(dji_on_step(&g_dji, 4U) == 0 && g_dji.timeout_count == 1U,
           "partial prefix reaches the final timeout microsecond");
    ASSERT(dji_on_recv(&g_dji, NULL, 0U) == 0 && g_dji.timeout_count == 1U,
           "zero-length receive does not reload timeout");
    ASSERT(dji_on_step(&g_dji, 1U) == 0 && g_dji.index == 0U,
           "partial prefix expires at the original deadline");

    (void)memset(stream, 0, sizeof(stream));
    U16_SET_FIELD(raw_version_length, 0U, 3U, 1U);
    U16_SET_FIELD(raw_version_length, 3U, 13U, 60U);
    false_prefix->sof = DJI_SOFT;
    false_prefix->version_length = raw_version_length;
    false_prefix->crc8 = _crc8(
        (const uint8_t *)(const void *)false_prefix,
        offsetof(struct dji_test_frame_prefix_view, crc8));
    (void)memcpy(&stream[sizeof(*false_prefix)], valid, valid_length);
    _setup(0U);
    ASSERT(dji_on_recv(&g_dji, stream,
                       valid_length + sizeof(*false_prefix)) == 0 &&
               g_msg_count == 1U && g_dji.index == 0U,
           "unsupported-version prefix cannot block a valid frame");

    (void)memset(stream, 0, sizeof(stream));
    raw_version_length = 0U;
    U16_SET_FIELD(raw_version_length, 3U, 13U, 60U);
    U8_SET_FIELD(raw_type_reserved, 0U, 1U, 1U);
    false_envelope->prefix.sof = DJI_SOFT;
    false_envelope->prefix.version_length = raw_version_length;
    false_envelope->type_reserved = raw_type_reserved;
    false_envelope->prefix.crc8 = _crc8(
        (const uint8_t *)(const void *)false_envelope,
        offsetof(struct dji_test_frame_prefix_view, crc8));
    (void)memcpy(&stream[sizeof(*false_envelope)], valid, valid_length);
    _setup(0U);
    ASSERT(dji_on_recv(&g_dji, stream,
                       valid_length + sizeof(*false_envelope)) == 0 &&
               g_msg_count == 1U && g_dji.index == 0U,
           "response-type prefix cannot block a valid request");

    PASS("guard_boundary");
    return true;
}

/// @brief 验证公开的应答错误路径以及零负载应答的边界。
/// @return 通过时返回 true。
static bool test_echo_error(void)
{
    struct dji object;
    struct dji_config no_send = {
        .timeout = 1U,
        .on_send = NULL,
        .on_message = _on_msg,
    };
    uint8_t request[32];
    uint8_t too_large[DJI_BUFFER_SIZE] = {0};
    const uint32_t request_length =
        _build_request(request, 1U, 2U, 3U, NULL, 0U);

    ASSERT(dji_init(&object, &no_send) == 0, "init without sender");
    ASSERT(dji_echo(&object, NULL, 0U) == ENODEV,
           "echo requires accepted request correlation");
    ASSERT(dji_on_recv(&object, request, request_length) == 0,
           "request establishes correlation without a sender");
    ASSERT(dji_echo(&object, NULL, 0U) == ENODEV,
           "missing sender is reported after correlation exists");

    _setup(1U);
    ASSERT(dji_echo(&g_dji, NULL, 0U) == ENODEV && g_send_count == 0U,
           "initial object cannot send an uncorrelated response");
    ASSERT(dji_on_recv(&g_dji, request, request_length) == 0,
           "valid request establishes echo correlation");
    ASSERT(dji_echo(&g_dji, NULL, 0U) == 0, "zero-payload echo");
    ASSERT(g_send_count == 1U && g_last_tx_len == 15U,
           "zero-payload response has minimum frame length");
    ASSERT(dji_echo(&g_dji, NULL, 1U) == EINVAL,
           "nonzero length requires data");
    ASSERT(dji_echo(&g_dji, too_large,
                    DJI_BUFFER_SIZE - 14U) == EINVAL,
           "payload exceeding frame capacity rejected");

    PASS("echo_error");
    return true;
}

/// @brief 保证解析缓冲区与请求元数据在实例之间相互隔离。
/// @return 通过时返回 true。
static bool test_isolation(void)
{
    struct dji first;
    struct dji second;
    struct dji_config config = {
        .timeout = 3U,
        .on_send = _on_send,
        .on_message = _on_msg,
    };
    uint8_t frame_a[32];
    uint8_t frame_b[32];
    const uint8_t payload_a = 0x11U;
    const uint8_t payload_b = 0x22U;
    const uint32_t len_a =
        _build_request(frame_a, 1U, 0x1001U, 2U, &payload_a, 1U);
    const uint32_t len_b =
        _build_request(frame_b, 3U, 0x2002U, 4U, &payload_b, 1U);

    g_msg_count = 0U;
    g_last_self = NULL;
    ASSERT(dji_init(&first, &config) == 0 &&
           dji_init(&second, &config) == 0,
           "initialize two parsers");
    ASSERT(dji_on_recv(&first, frame_a, 5U) == 0,
           "first instance retains partial frame");
    ASSERT(first.index == 5U && second.index == 0U,
           "partial buffers are isolated");
    ASSERT(dji_on_recv(&second, frame_b, len_b) == 0,
           "second instance parses independently");
    ASSERT(g_last_self == &second && second.cmd == 0x2002U &&
           first.cmd == 0U,
           "second metadata does not alter first");
    ASSERT(dji_on_recv(&first, &frame_a[5], len_a - 5U) == 0,
           "first instance completes later");
    ASSERT(g_last_self == &first && first.cmd == 0x1001U &&
           second.cmd == 0x2002U,
           "both instances retain independent correlation");

    PASS("isolation");
    return true;
}

/// @brief 允许在同步消息回调中发送一个应答。
/// @return 通过时返回 true。
static bool test_echo_integration(void)
{
    uint8_t request[32];
    const struct dji_test_frame_view *response;
    const uint8_t payload = 0x11U;
    const uint32_t request_length =
        _build_request(request, 0x12345678UL, 0x1001U, 0x2002U,
                       &payload, sizeof(payload));

    _setup(2U);
    g_echo_on_message = true;
    ASSERT(dji_on_recv(&g_dji, request, request_length) == 0,
           "request invokes message callback");
    ASSERT(g_msg_count == 1U && g_send_count == 1U &&
               g_message_echo_result == 0,
           "message callback sends one nested echo");
    ASSERT(g_last_tx_len == 15U, "nested echo has minimum frame length");
    response = (const struct dji_test_frame_view *)(const void *)g_last_tx;
    ASSERT(U8_GET_FIELD(response->type_reserved, 0U, 1U) == 1U &&
               LE32_TO_CPU(response->keep) == 0x12345678UL &&
               LE16_TO_CPU(response->cmd) == 0x1001U &&
               LE16_TO_CPU(response->seq) == 0x2002U,
           "nested echo uses committed request correlation");

    PASS("echo_integration");
    return true;
}

/// @brief 穷举线上长度字段与主机分块长度，并验证恢复能力。
/// @return 通过时返回 true。
static bool test_length_boundary(void)
{
    uint8_t prefix[sizeof(struct dji_test_frame_prefix_view)] = {0};
    struct dji_test_frame_prefix_view *prefix_view =
        (struct dji_test_frame_prefix_view *)(void *)prefix;
    uint8_t valid[32];
    uint8_t noise[DJI_BUFFER_SIZE];
    const uint8_t payload = 0x5AU;
    const uint32_t valid_length =
        _build_request(valid, 1U, 2U, 3U, &payload, sizeof(payload));

    prefix_view->sof = DJI_SOFT;
    (void)memset(noise, 0x55, sizeof(noise));
    for (uint32_t declared = 0U; declared <= DJI_FRAME_LENGTH_MAX; declared++)
    {
        uint16_t raw_version_length = 0U;

        _setup(1U);
        U16_SET_FIELD(raw_version_length, 3U, 13U, declared);
        prefix_view->version_length = raw_version_length;
        prefix_view->crc8 = _crc8(
            (const uint8_t *)(const void *)prefix_view,
            offsetof(struct dji_test_frame_prefix_view, crc8));
        ASSERT(dji_on_recv(&g_dji, prefix, sizeof(prefix)) == 0,
               "every 13-bit declared length is handled safely");
        ASSERT(dji_on_step(&g_dji, 1U) == 0,
               "every incomplete or rejected length converges on timeout");
        ASSERT(dji_on_recv(&g_dji, valid, valid_length) == 0 &&
                   g_msg_count == 1U,
               "valid frame recovers after every declared length");
    }
    for (uint32_t length = 0U; length <= sizeof(noise); length++)
    {
        _setup(1U);
        ASSERT(dji_on_recv(&g_dji, noise, length) == 0,
               "every host chunk length through capacity is accepted");
        ASSERT(dji_on_step(&g_dji, 1U) == 0,
               "noise chunk converges on timeout");
        ASSERT(dji_on_recv(&g_dji, valid, valid_length) == 0 &&
                   g_msg_count == 1U,
               "valid frame recovers after every host chunk length");
    }

    PASS("length_boundary");
    return true;
}

/// @brief 验证在 5 亿次确定性随机流分块之后的恢复能力。
/// @return 通过时返回 true。
static bool test_stress_random_chunks(void)
{
    static uint8_t noise[65536U];
    uint8_t valid[32];
    const uint8_t payload = 0x5AU;
    const uint32_t valid_length =
        _build_request(valid, 1U, 2U, 3U, &payload, sizeof(payload));
    uint32_t state = 0xD7105EEDUL;
    uint32_t msg_before;
    uint64_t calls;
    uint64_t next_report;

    printf("\n    filling noise buffer...");
    for (uint32_t j = 0U; j < sizeof(noise); j++)
    {
        state = (state * 1664525UL) + 1013904223UL;
        noise[j] = (uint8_t)(state & 0xFFU);
    }

    _setup(1U);
    printf("\n    seed=%lu  running random chunks...", (unsigned long)state);
    calls = 0ULL;
    next_report = 100000000ULL;

    for (uint64_t i = 0ULL; i < 500000000ULL; i++)
    {
        uint32_t length;
        uint32_t offset;

        state = (state * 1664525UL) + 1013904223UL;
        length = (state % DJI_BUFFER_SIZE) + 1U;
        state = (state * 1664525UL) + 1013904223UL;
        offset = state % (sizeof(noise) - DJI_BUFFER_SIZE);
        if ((offset + length) <= sizeof(noise))
        {
            ASSERT(dji_on_recv(&g_dji, &noise[offset], length) == 0,
                   "random slice handled");
            calls++;
        }
        else
        {
            uint32_t part1 = (uint32_t)(sizeof(noise) - offset);

            ASSERT(dji_on_recv(&g_dji, &noise[offset], part1) == 0,
                   "random slice part a");
            ASSERT(dji_on_recv(&g_dji, noise, length - part1) == 0,
                   "random slice part b");
            calls += 2ULL;
        }

        if (calls >= next_report)
        {
            printf("\n    %lluM calls ...", (unsigned long long)(calls / 1000000ULL));
            next_report = calls + 100000000ULL;
        }
    }

    printf("\n    total calls=%llu  verifying recovery...",
           (unsigned long long)calls);
    ASSERT(dji_on_step(&g_dji, 1U) == 0,
           "timeout clears any incomplete random tail");
    msg_before = g_msg_count;
    ASSERT(dji_on_recv(&g_dji, valid, valid_length) == 0,
           "valid frame after 500M random chunks");
    ASSERT(g_msg_count == (msg_before + 1U),
           "valid frame recovered after 500M random chunks");

    PASS("stress_random_chunks");
    return true;
}

/// @brief 在必定被拒绝的位置注入 5 亿次单字节异常，
///        并验证每个异常都被拒绝且不产生任何状态副作用。
/// @return 通过时返回 true。
static bool test_stress_anomaly_injection(void)
{
    uint8_t frame[32];
    uint8_t recovery[32];
    const uint8_t payload = 0xA5U;
    const uint32_t frame_length =
        _build_request(frame, 1U, 2U, 3U, &payload, sizeof(payload));
    const uint32_t recovery_length =
        _build_request(recovery, 4U, 5U, 6U, &payload, sizeof(payload));
    const uint8_t reject_positions[] = {
        0U,                                      /* SOF */
        1U, 2U,                                  /* version + length 高/低字节 */
        3U,                                      /* CRC8 */
        4U,                                      /* type / reserved */
        (uint8_t)(frame_length - 2U),            /* CRC16 高字节 */
        (uint8_t)(frame_length - 1U)             /* CRC16 低字节 */
    };
    const uint32_t num_pos = (uint32_t)(sizeof(reject_positions) /
                                        sizeof(reject_positions[0]));
    uint64_t injected;
    uint64_t missed;
    uint64_t next_report;
    uint32_t state;
    uint32_t msg_before;

    /* 校验测试夹具：所有拒绝位置都落在帧范围内。 */
    for (uint32_t k = 0U; k < num_pos; k++)
    {
        ASSERT(reject_positions[k] < frame_length,
               "reject position within frame");
    }

    _setup(1U);
    printf("\n    running anomaly injection...");
    state = 0xD7105EEDUL;
    injected = 0ULL;
    missed = 0ULL;
    next_report = 100000000ULL;

    for (uint64_t i = 0ULL; i < 500000000ULL; i++)
    {
        uint8_t pos;
        uint8_t original;
        uint32_t msg_pre;
        bool req_pre;
        uint32_t keep_pre;
        uint16_t cmd_pre;
        uint16_t seq_pre;
        uint32_t send_pre;

        state = (state * 1664525UL) + 1013904223UL;
        pos = reject_positions[state % num_pos];
        original = frame[pos];

        msg_pre = g_msg_count;
        req_pre = g_dji.has_request;
        keep_pre = g_dji.keep;
        cmd_pre = g_dji.cmd;
        seq_pre = g_dji.seq;
        send_pre = g_send_count;

        frame[pos] ^= 0x01U;
        ASSERT(dji_on_recv(&g_dji, frame, frame_length) == 0,
               "anomaly frame accepted by API");

        if ((g_msg_count != msg_pre) || (g_dji.has_request != req_pre) ||
            (g_dji.keep != keep_pre) || (g_dji.cmd != cmd_pre) ||
            (g_dji.seq != seq_pre) || (g_send_count != send_pre))
        {
            missed++;
        }
        injected++;

        frame[pos] = original;

        if (injected >= next_report)
        {
            printf("\n    %lluM / 500M  injected=%llu missed=%llu",
                   (unsigned long long)(injected / 1000000ULL),
                   (unsigned long long)injected,
                   (unsigned long long)missed);
            next_report = injected + 100000000ULL;
        }
    }

    ASSERT(missed == 0ULL,
           "every guaranteed-rejection anomaly was rejected");
    ASSERT(injected == 500000000ULL, "all injections counted");

    msg_before = g_msg_count;
    ASSERT(dji_on_recv(&g_dji, recovery, recovery_length) == 0,
           "recovery frame after anomaly stress");
    ASSERT(g_msg_count == (msg_before + 1U),
           "parser recovered after 500M anomalies");

    PASS("stress_anomaly_injection");
    return true;
}

static const test_t tests[] = {
    {"create_delete", test_create_delete},
    {"golden_frame", test_golden_frame},
    {"split_boundary", test_split_boundary},
    {"recovery_boundary", test_recovery_boundary},
    {"timeout_boundary", test_timeout_boundary},
    {"echo_boundary", test_echo_boundary},
    {"null_error", test_null_error},
    {"init_reinit", test_init_reinit},
    {"validate_order", test_validate_order},
    {"reserved_boundary", test_reserved_boundary},
    {"resync_boundary", test_resync_boundary},
    {"guard_boundary", test_guard_boundary},
    {"echo_error", test_echo_error},
    {"isolation", test_isolation},
    {"echo_integration", test_echo_integration},
    {"length_boundary", test_length_boundary},
    {"stress_random_chunks", test_stress_random_chunks},
    {"stress_anomaly_injection", test_stress_anomaly_injection},
};

/// @brief 运行 DJI SIL 测试套件。
/// @return 全部通过时返回 0，出现任何失败时返回 1。
int main(void)
{
    uint32_t pass = 0U;
    uint32_t fail = 0U;
    const uint32_t total = (uint32_t)(sizeof(tests) / sizeof(tests[0]));

    printf("=== dji SIL Tests ===\n");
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
