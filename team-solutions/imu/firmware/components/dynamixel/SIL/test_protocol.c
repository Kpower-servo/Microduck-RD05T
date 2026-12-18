/// @file test_protocol.c
/// @brief 独立的线上格式、边界与流逝时间回归测试。
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "base.h"
#include "dynamixel.h"

#define CHECK(condition, label) do { if (!(condition)) { \
    printf("FAIL: %s (%s:%d)\n", (label), __func__, __LINE__); return false; \
} } while (0)
#define WIRE_CAPACITY 90000U
#define GUARD_SIZE 65542U

#pragma pack(push, 1)
union test_packet
{
    uint8_t bytes[WIRE_CAPACITY];
    struct
    {
        uint8_t header[4];
        uint8_t id;
        uint16_t length;
        uint8_t instruction;
        uint8_t parameters[WIRE_CAPACITY - 8U];
    } view;
};
union test_word
{
    uint8_t bytes[2];
    uint16_t value;
};
#pragma pack(pop)

_Static_assert(sizeof(union test_packet) == WIRE_CAPACITY, "packet size");
_Static_assert(offsetof(union test_packet, view.length) == 5U, "length offset");
_Static_assert(offsetof(union test_packet, view.instruction) == 7U, "instruction offset");
_Static_assert(sizeof(union test_word) == 2U, "word size");

struct test_trace
{
    uint32_t messages;
    uint32_t sends;
    uint32_t length;
    bool overflow;
    struct
    {
        uint8_t id;
        uint8_t instruction;
        uint8_t member_index;
        uint16_t member_address;
        uint16_t member_len;
        uint16_t len;
    } message;
    const void *reply_data;
    error_t status;
    uint8_t parameters[65542U];
    uint8_t output[65542U];
};

struct test_fixture
{
    uint8_t before[32];
    struct dynamixel node;
    uint8_t after[GUARD_SIZE];
    struct test_trace trace;
};

static struct test_fixture _first;
#if DYNAMIXEL_BUFFER_SIZE >= 32U
static struct test_fixture _second;
#endif
static struct test_trace *_active_trace;
static union test_packet _packet;
static uint8_t _payload[65535U];

/// @brief 计算与组件查表实现相互独立的逐位 CRC。
/// @param data [in] 借用的字节序列。
/// @param length [in] data 中的字节数。
/// @return 使用多项式 0x8005、初始状态为零的 CRC-16。
static uint16_t _crc(const uint8_t *data, uint32_t length)
{
    uint16_t result = 0U;
    for (uint32_t i = 0U; i < length; ++i)
    {
        result ^= (uint16_t)((uint16_t)data[i] << 8U);
        for (uint32_t bit = 0U; bit < 8U; ++bit)
        {
            result = (result & 0x8000U) != 0U
                ? (uint16_t)((result << 1U) ^ 0x8005U)
                : (uint16_t)(result << 1U);
        }
    }
    return result;
}

/// @brief 构造一个仅在 Instruction 到 Parameters 之间做字节填充的指令包。
/// @param packet [out] 由调用方持有的包存储区。
/// @param id [in] 包目的地址。
/// @param instruction [in] 原始指令字节。
/// @param params [in] 参数；length 为零时为 NULL。
/// @param length [in] 未填充的参数长度，单位字节。
/// @return 编码后的线长度；长度无法表示时返回零。
static uint32_t _build(union test_packet *packet, uint8_t id, uint8_t instruction,
                       const uint8_t *params, uint32_t length)
{
    uint32_t out = 8U;
    uint8_t previous2 = 0U;
    uint8_t previous1 = instruction;
    union test_word tail = {.value = 0U};
    packet->view.header[0] = 0xFFU;
    packet->view.header[1] = 0xFFU;
    packet->view.header[2] = 0xFDU;
    packet->view.header[3] = 0U;
    packet->view.id = id;
    packet->view.instruction = instruction;
    for (uint32_t i = 0U; i < length; ++i)
    {
        uint8_t value = params[i];
        packet->bytes[out++] = value;
        if ((i >= 1U) && (previous2 == 0xFFU) &&
            (previous1 == 0xFFU) && (value == 0xFDU))
        {
            packet->bytes[out++] = 0xFDU;
        }
        previous2 = previous1;
        previous1 = value;
    }
    if (out + 2U > 65542U)
    {
        return 0U;
    }
    packet->view.length = CPU_TO_LE16((uint16_t)(out - 5U));
    tail.value = CPU_TO_LE16(_crc(packet->bytes, out));
    (void)memcpy(&packet->bytes[out], tail.bytes, sizeof(tail));
    return out + 2U;
}

/// @brief 捕获一次同步发送，不重入协议实例。
/// @param data [in] 借用的待发送字节，仅在本次回调期间有效。
/// @param length [in] 待发送的线长度，单位字节。
static void _send(const void *data, uint32_t length)
{
    _active_trace->sends++;
    _active_trace->length = length;
    if (length > sizeof(_active_trace->output))
    {
        _active_trace->overflow = true;
        return;
    }
    (void)memcpy(_active_trace->output, data, length);
}

/// @brief 独立于解析器存储捕获归一化的回调参数。
/// @param self [in,out] 发起调用的夹具实例，无 API 重入。
/// @param address [in] 归一化的字节地址；控制操作为零。
/// @param data [in] 借用的回调字节；length 为零时未使用。
/// @param length [in] 回调字节数。
static void _record(dynamixel_t self, uint16_t address, const void *data, uint16_t length)
{
    _active_trace->messages++;
    _active_trace->message.id = self->id;
    _active_trace->message.instruction = self->instruction;
    _active_trace->message.member_index = self->member_index;
    _active_trace->message.member_address = address;
    _active_trace->message.member_len = length;
    _active_trace->message.len = length;
    if (length != 0U)
    {
        (void)memcpy(_active_trace->parameters, data, length);
    }
}

/// @brief 用选定的夹具字节填满整个被请求的读范围。
/// @param self [in,out] 发起调用的夹具实例，无 API 重入。
/// @param request [in] 不可变的描述符，带有可写输出存储，仅在本次回调期间有效。
/// @return 配置好的原始协议状态，或负的 errno。
static error_t _read(dynamixel_t self, const struct dynamixel_read *request)
{
    if (_active_trace->reply_data != NULL)
    {
        (void)memcpy(request->data, _active_trace->reply_data, request->length);
    }
    else
    {
        (void)memset(request->data, 0, request->length);
    }
    _record(self, request->addr, request->data, request->length);
    return _active_trace->status;
}

/// @brief 捕获一个已校验的本地写请求。
/// @param self [in,out] 发起调用的夹具实例，无 API 重入。
/// @param request [in] 借用的写请求。
/// @return 配置好的状态；遇到意外的写操作时返回负的 EINVAL。
static error_t _write(dynamixel_t self, const struct dynamixel_write *request)
{
    if ((request == NULL) ||
        ((self->instruction != DYNAMIXEL_INST_WRITE) &&
         (self->instruction != DYNAMIXEL_INST_REG_WRITE) &&
         (self->instruction != DYNAMIXEL_INST_SYNC_WRITE) &&
         (self->instruction != DYNAMIXEL_INST_BULK_WRITE)))
    {
        return -EINVAL;
    }
    if (request->reg != (self->instruction == DYNAMIXEL_INST_REG_WRITE))
    {
        return -EINVAL;
    }
    _record(self, request->addr, request->data, request->length);
    return _active_trace->status;
}

/// @brief 捕获已校验的控制参数。
/// @param self [in,out] 发起调用的夹具实例，无 API 重入。
/// @param instruction [in] 与实例元数据匹配的控制指令。
/// @param data [in] 借用的参数；length 为零时未使用。
/// @param length [in] 参数字节数。
/// @return 配置好的状态；元数据不一致时返回负的 EINVAL。
static error_t _control(dynamixel_t self, dynamixel_instruction_t instruction,
                         const void *data, uint16_t length)
{
    if (self->instruction != instruction)
    {
        return -EINVAL;
    }
    _record(self, 0U, data, length);
    return _active_trace->status;
}

/// @brief 用显式的时序配置重置一个带独立哨兵保护的夹具。
/// @param fixture [out] 要初始化的夹具。
/// @param id [in] 本地从机 ID。
/// @param baud [in] 总线波特率选择；`DYNAMIXEL_BAUD_DISABLED` 表示不使用时隙间隔。
/// @param timeout [in] 残缺包接收超时，单位微秒。
/// @return 初始化成功返回 true。
static bool _setup(struct test_fixture *fixture, uint8_t id, dynamixel_baud_t baud,
                   uint16_t timeout)
{
    const struct dynamixel_config config = {
        .id = id, .model_number = 0x1234U, .firmware_version = 0x56U,
        .timeout = timeout, .baud = baud, .return_delay_us = 500U,
        .on_send = _send, .on_read = _read, .on_write = _write,
        .on_control = _control
    };
    (void)memset(fixture, 0, sizeof(*fixture));
    (void)memset(fixture->before, 0xC3, sizeof(fixture->before));
    (void)memset(fixture->after, 0xA5, sizeof(fixture->after));
    _active_trace = &fixture->trace;
    CHECK(dynamixel_init(&fixture->node, &config) == 0, "initialize fixture");
    return true;
}

/// @brief 把构造好的请求送入夹具，并校验回调捕获容量。
/// @param fixture [in,out] 接收侧夹具。
/// @param id [in] 包目的地址。
/// @param instruction [in] 指令字节。
/// @param params [in] 参数；length 为零时为 NULL。
/// @param length [in] 参数长度，单位字节。
/// @return 包编码与字节接收都成功时返回 true。
static bool _request(struct test_fixture *fixture, uint8_t id, uint8_t instruction,
                     const uint8_t *params, uint32_t length)
{
    uint32_t wire_length = _build(&_packet, id, instruction, params, length);
    _active_trace = &fixture->trace;
    CHECK(wire_length != 0U, "test request fits wire length");
    CHECK(dynamixel_on_recv(&fixture->node, _packet.bytes, wire_length) == 0,
          "ingest request");
    CHECK(!fixture->trace.overflow, "callback capture remains bounded");
    return true;
}

/// @brief 在长度与解析器操作之后检查对象相邻的哨兵字节。
/// @param fixture [in] 要检查的夹具。
/// @return 两侧哨兵都未改变时返回 true。
static bool _guards(const struct test_fixture *fixture)
{
    for (uint32_t i = 0U; i < sizeof(fixture->before); ++i)
    {
        CHECK(fixture->before[i] == 0xC3U, "leading object guard");
    }
    for (uint32_t i = 0U; i < sizeof(fixture->after); ++i)
    {
        CHECK(fixture->after[i] == 0xA5U, "trailing object guard");
    }
    CHECK(!fixture->trace.overflow, "bounded callback output");
    return true;
}

#if DYNAMIXEL_BUFFER_SIZE >= 32U
/// @brief 检查被拒绝的包不会破坏更早的自动应答，也不会影响后续恢复。
/// @param id [in] 畸形包的目的地址。
/// @param instruction [in] 畸形指令字节。
/// @param params [in] 畸形参数；length 为零时为 NULL。
/// @param length [in] 参数长度，单位字节。
/// @return 拒绝没有产生任何应用侧或应答侧副作用时返回 true。
static bool _rejected(uint8_t id, uint8_t instruction, const uint8_t *params,
                      uint32_t length)
{
    CHECK(_setup(&_first, 1U, DYNAMIXEL_BAUD_DISABLED, 1500U), "setup rejection");
    CHECK(_request(&_first, 1U, DYNAMIXEL_INST_ACTION, NULL, 0U), "arm old reply");
    CHECK(_first.trace.messages == 1U, "old ACTION delivered");
    CHECK(_request(&_first, id, instruction, params, length), "feed rejected request");
    CHECK(_first.trace.messages == 1U, "rejection has no callback");
    CHECK(_first.trace.sends == 0U, "rejection emits no reply");
    CHECK(_first.node.pending, "rejection preserves old automatic reply");
    CHECK(dynamixel_on_step(&_first.node, 500U) == 0, "flush old reply");
    CHECK(_first.trace.sends == 1U && _first.trace.length == 11U,
          "old ACTION reply remains intact");
    CHECK(_request(&_first, 1U, DYNAMIXEL_INST_ACTION, NULL, 0U), "recover request");
    CHECK(_first.trace.messages == 2U, "valid request after rejection delivered");
    CHECK(_guards(&_first), "rejection guards");
    return true;
}
#endif

/// @brief 用官方单播 Ping 向量校准独立构造器。
/// @return 字面量包与零参数 Status 都正确时返回 true。
static bool test_golden(void)
{
    static const uint8_t ping[] = {
        0xFFU, 0xFFU, 0xFDU, 0x00U, 0x01U, 0x03U, 0x00U, 0x01U, 0x19U, 0x4EU
    };
    CHECK(_build(&_packet, 1U, DYNAMIXEL_INST_PING, NULL, 0U) == sizeof(ping),
          "golden Ping length");
    CHECK(memcmp(_packet.bytes, ping, sizeof(ping)) == 0, "official Ping bytes");
    CHECK(_setup(&_first, 1U, DYNAMIXEL_BAUD_DISABLED, 1500U), "setup minimum packet");
    CHECK(_request(&_first, 1U, DYNAMIXEL_INST_ACTION, NULL, 0U), "minimum ACTION");
    CHECK(_first.trace.messages == 1U, "minimum ACTION callback");
    CHECK(_first.node.pending, "minimum status automatically staged");
    CHECK(dynamixel_on_step(&_first.node, 499U) == 0, "before return delay");
    CHECK(_first.trace.sends == 0U, "no early response");
    CHECK(dynamixel_on_step(&_first.node, 1U) == 0, "exact return delay");
    CHECK(_first.trace.sends == 1U && _first.trace.length == 11U, "minimum status sent");
    CHECK(_guards(&_first), "minimum guards");
    return true;
}

/// @brief 遍历完整的 uint16 Read 长度域，验证自动应答始终有界。
/// @return 每个被接受和被拒绝的长度都给出正确的可观察结果时返回 true。
static bool test_read_lengths(void)
{
    const uint32_t maximum = DYNAMIXEL_BUFFER_SIZE - 11U;
    (void)memset(_payload, 0xAA, sizeof(_payload));
    CHECK(_setup(&_first, 1U, DYNAMIXEL_BAUD_DISABLED, 1500U), "setup complete Read length domain");
    _first.trace.reply_data = _payload;
    for (uint32_t length = 0U; length <= UINT16_MAX; ++length)
    {
        const uint16_t parameters[2] = {CPU_TO_LE16(0U), CPU_TO_LE16((uint16_t)length)};
        const uint32_t messages = _first.trace.messages;
        const uint32_t sends = _first.trace.sends;
        CHECK(_request(&_first, 1U, DYNAMIXEL_INST_READ,
                       (const uint8_t *)(const void *)parameters, sizeof(parameters)),
              "feed real Read length");
        CHECK(dynamixel_on_step(&_first.node, UINT32_MAX) == 0, "finish requested response");
        if ((length == 0U) || (DYNAMIXEL_BUFFER_SIZE < 14U))
        {
            CHECK(_first.trace.messages == messages && _first.trace.sends == sends,
                  "zero-length or unbufferable request has no effects");
            continue;
        }
        if (length > maximum)
        {
            CHECK(_first.trace.messages == messages && _first.trace.sends == sends + 1U &&
                  _first.trace.length == 11U &&
                  _first.trace.output[8] == DYNAMIXEL_ERROR_DATA_LIMIT,
                  "oversized read cannot expose undersized callback storage");
            continue;
        }
        CHECK(_first.trace.messages == messages + 1U && _first.trace.sends == sends + 1U &&
              _first.trace.length == length + 11U, "one full-width callback and reply");
        if ((length == 1U) || (length == maximum) || (length == 245U) ||
            (length == 65525U) || (length == 65526U) || (length == 65527U))
        {
            union test_word tail = {.value = 0U};
            (void)memcpy(tail.bytes, &_first.trace.output[length + 9U], sizeof(tail));
            CHECK(LE16_TO_CPU(tail.value) == _crc(_first.trace.output, length + 9U),
                  "boundary response CRC");
            CHECK(memcmp(&_first.trace.output[9], _payload, length) == 0,
                  "boundary response data");
        }
    }
    CHECK(_guards(&_first), "all Read lengths preserve guards");
    const uint32_t sends = _first.trace.sends;
    CHECK(_request(&_first, 1U, DYNAMIXEL_INST_ACTION, NULL, 0U), "recover with minimum request");
    CHECK(dynamixel_on_step(&_first.node, UINT32_MAX) == 0 &&
          _first.trace.sends == sends + 1U && _first.trace.length == 11U,
          "automatic reply recovers after length domain");
    return true;
}

/// @brief 在本地边界与 16 位线长度边界上检查字节填充的膨胀结果。
/// @return 应答与独立计算的字节一致，或返回有界错误并能恢复时返回 true。
static bool test_read_stuffing_boundary(void)
{
    const uint32_t boundary = (DYNAMIXEL_BUFFER_SIZE - 11U) * 3U / 4U;
    const uint32_t start = boundary > 2U ? boundary - 2U : 0U;
    const uint32_t finish = boundary + 3U;
    union test_packet expected;
    for (uint32_t i = 0U; i < sizeof(_payload); ++i)
    {
        _payload[i] = i % 3U == 2U ? 0xFDU : 0xFFU;
    }
    for (uint32_t length = start; length <= finish; ++length)
    {
        const uint32_t wire_length = 11U + length + length / 3U;
        const uint16_t parameters[2] = {CPU_TO_LE16(0U), CPU_TO_LE16((uint16_t)length)};
        CHECK(_setup(&_first, 1U, DYNAMIXEL_BAUD_DISABLED, 1500U), "setup stuffed response boundary");
        _first.trace.reply_data = _payload;
        CHECK(_request(&_first, 1U, DYNAMIXEL_INST_READ,
                       (const uint8_t *)(const void *)parameters, sizeof(parameters)),
              "request stuffed table range");
        CHECK(dynamixel_on_step(&_first.node, 1500U) == 0, "finish response or rejected input");
        if ((length == 0U) || (DYNAMIXEL_BUFFER_SIZE < 14U))
        {
            CHECK(_first.trace.messages == 0U && _first.trace.sends == 0U,
                  "unbufferable or empty read stays silent");
            CHECK(_guards(&_first), "small capacity guards");
            continue;
        }
        if (wire_length > DYNAMIXEL_BUFFER_SIZE)
        {
            CHECK(_first.trace.sends == 1U && _first.trace.length == 11U &&
                  _first.trace.output[8] == DYNAMIXEL_ERROR_DATA_LIMIT,
                  "stuffing overflow produces bounded protocol error");
            const uint16_t recovery[2] = {CPU_TO_LE16(0U), CPU_TO_LE16(1U)};
            CHECK(_request(&_first, 1U, DYNAMIXEL_INST_READ,
                           (const uint8_t *)(const void *)recovery, sizeof(recovery)),
                  "small read after stuffing overflow");
            CHECK(dynamixel_on_step(&_first.node, 500U) == 0 &&
                  _first.trace.sends == 2U && _first.trace.length == 12U,
                  "next read recovers after overflow");
            CHECK(_guards(&_first), "overflow guards");
            continue;
        }
        CHECK(_first.trace.sends == 1U && _first.trace.length == wire_length,
              "stuffed response exact wire length");
        _packet.bytes[0] = 0U;
        (void)memcpy(&_packet.bytes[1], _payload, length);
        CHECK(_build(&expected, 1U, DYNAMIXEL_INST_STATUS, _packet.bytes, length + 1U) == wire_length,
              "independent stuffed status length");
        CHECK(memcmp(expected.bytes, _first.trace.output, wire_length) == 0,
              "independent stuffed status bytes and CRC");
        CHECK(_guards(&_first), "stuffed response guards");
    }
    return true;
}

#if DYNAMIXEL_BUFFER_SIZE >= 32U
/// @brief 验证每一种普通组格式都能解析出靠后的本地成员，并拒绝单播。
/// @return 元数据、写切片和仅广播行为都正确时返回 true。
static bool test_groups(void)
{
    static const uint8_t sync_read[] = {0xFFU, 0xFFU, 1U, 0U, 5U, 1U};
    static const uint8_t sync_write[] = {0xFFU, 0xFFU, 1U, 0U, 5U, 0xAAU, 1U, 0xBBU};
    static const uint8_t bulk_read[] = {5U, 0x90U, 0U, 2U, 0U, 1U, 0xFFU, 0xFFU, 1U, 0U};
    static const uint8_t bulk_write[] = {
        5U, 0x90U, 0U, 2U, 0U, 0xAAU, 0xAAU, 1U, 0xFFU, 0xFFU, 1U, 0U, 0xBBU
    };
    static const struct
    {
        uint8_t instruction;
        const uint8_t *parameters;
        uint32_t length;
        bool write;
    } cases[] = {
        {DYNAMIXEL_INST_SYNC_READ, sync_read, sizeof(sync_read), false},
        {DYNAMIXEL_INST_SYNC_WRITE, sync_write, sizeof(sync_write), true},
        {DYNAMIXEL_INST_BULK_READ, bulk_read, sizeof(bulk_read), false},
        {DYNAMIXEL_INST_BULK_WRITE, bulk_write, sizeof(bulk_write), true}
    };
    for (uint32_t i = 0U; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        CHECK(_setup(&_first, 1U, DYNAMIXEL_BAUD_DISABLED, 1500U), "setup group");
        CHECK(_request(&_first, 0xFEU, cases[i].instruction, cases[i].parameters,
                       cases[i].length), "valid group packet");
        CHECK(_first.trace.messages == 1U, "one group callback");
        CHECK(_first.trace.message.member_index == 1U, "member order retained");
        CHECK(_first.trace.message.member_address == 65535U &&
              _first.trace.message.member_len == 1U, "end-of-table member range");
        if (cases[i].write)
        {
            CHECK(_first.trace.message.len == 1U && _first.trace.parameters[0] == 0xBBU,
                  "write callback contains only local data");
            CHECK(!_first.node.pending && _first.trace.sends == 0U,
                  "broadcast write never replies");
        }
        CHECK(_rejected(1U, cases[i].instruction, cases[i].parameters, cases[i].length),
              "group instruction rejects unicast target");
        for (uint32_t length = 0U; length < cases[i].length; ++length)
        {
            CHECK(_rejected(0xFEU, cases[i].instruction, cases[i].parameters, length),
                  "all parameter truncations reject or ignore absent local member");
        }
    }
    return true;
}

/// @brief 在配置的接收容量范围内演练每一种合法的成员数量。
/// @return 能容纳的组都到达其最后一个成员，超大的组不产生任何影响时返回 true。
static bool test_group_capacity(void)
{
    static const uint8_t sync_prefix[] = {0x20U, 0U, 1U, 0U};
    static const uint8_t sync_member[] = {0U, 0x5AU};
    static const uint8_t bulk_member[] = {0U, 0x20U, 0U, 1U, 0U, 0x5AU};
    static const struct
    {
        uint8_t instruction;
        const uint8_t *entry;
        uint32_t entry_length;
        bool sync;
        bool write;
    } cases[] = {
        {.instruction = DYNAMIXEL_INST_BULK_READ, .entry = bulk_member,
         .entry_length = 5U, .sync = false, .write = false},
        {.instruction = DYNAMIXEL_INST_FAST_BULK_READ, .entry = bulk_member,
         .entry_length = 5U, .sync = false, .write = false},
        {.instruction = DYNAMIXEL_INST_SYNC_WRITE, .entry = sync_member,
         .entry_length = sizeof(sync_member), .sync = true, .write = true},
        {.instruction = DYNAMIXEL_INST_BULK_WRITE, .entry = bulk_member,
         .entry_length = sizeof(bulk_member), .sync = false, .write = true}
    };

    for (uint32_t kind = 0U; kind < sizeof(cases) / sizeof(cases[0]); ++kind)
    {
        uint32_t parameter_length = 0U;
        if (cases[kind].sync)
        {
            (void)memcpy(_payload, sync_prefix, sizeof(sync_prefix));
            parameter_length = sizeof(sync_prefix);
        }
        for (uint16_t count = 1U; count <= 253U; ++count)
        {
            const uint8_t local_id = (uint8_t)(count - 1U);
            (void)memcpy(&_payload[parameter_length], cases[kind].entry, cases[kind].entry_length);
            _payload[parameter_length] = local_id;
            parameter_length += cases[kind].entry_length;
            CHECK(_setup(&_first, local_id, DYNAMIXEL_BAUD_DISABLED, 1500U), "setup group capacity");
            CHECK(_request(&_first, 0xFEU, cases[kind].instruction, _payload, parameter_length),
                  "feed group capacity request");
            const uint32_t wire_length = 7U + LE16_TO_CPU(_packet.view.length);
            const bool fits = wire_length <= DYNAMIXEL_BUFFER_SIZE;
            CHECK(_first.trace.messages == (fits ? 1U : 0U), "callback follows actual wire capacity");
            CHECK(_guards(&_first), "group capacity guards");
            if (!fits)
            {
                CHECK(!_first.node.pending && _first.trace.sends == 0U, "oversized group has no reply");
                continue;
            }
            CHECK(_first.trace.message.member_index == count - 1U, "last group member retained");
            CHECK(_first.trace.message.member_address == 0x20U &&
                  _first.trace.message.member_len == 1U, "last member address and length");
            if (cases[kind].write)
            {
                CHECK(_first.trace.parameters[0] == 0x5AU, "last member write data");
                CHECK(!_first.node.pending && _first.trace.sends == 0U, "group write stays silent");
            }
        }
    }
    return true;
}

/// @brief 拒绝重复、保留、空、溢出以及部分合法的成员列表。
/// @return 每个畸形组都没有回调或状态影响，且都能恢复时返回 true。
static bool test_group_errors(void)
{
    static const uint8_t sync_write_short[] = {0x74U, 0U, 2U, 0U, 1U, 0xAAU};
    static const uint8_t sync_write_tail[] = {0x74U, 0U, 2U, 0U, 1U, 0xAAU, 0xBBU, 2U, 0xCCU};
    static const uint8_t bulk_write_short[] = {1U, 0x74U, 0U, 2U, 0U, 0xAAU};
    static const uint8_t bulk_write_tail[] = {1U, 0x74U, 0U, 1U, 0U, 0xAAU, 2U, 0U};
    static const uint8_t bulk_read_tail[] = {1U, 0x92U, 0U, 1U, 0U, 5U, 0x90U};
    CHECK(_rejected(0xFEU, 0x83U, sync_write_short, sizeof(sync_write_short)), "short local Sync Write");
    CHECK(_rejected(0xFEU, 0x83U, sync_write_tail, sizeof(sync_write_tail)), "short trailing Sync Write");
    CHECK(_rejected(0xFEU, 0x93U, bulk_write_short, sizeof(bulk_write_short)), "short local Bulk Write");
    CHECK(_rejected(0xFEU, 0x93U, bulk_write_tail, sizeof(bulk_write_tail)), "short trailing Bulk Write");
    CHECK(_rejected(0xFEU, 0x92U, bulk_read_tail, sizeof(bulk_read_tail)), "short trailing Bulk Read");
    for (uint32_t invalid = 253U; invalid <= 256U; ++invalid)
    {
        uint8_t bad_id = invalid == 256U ? 1U : (uint8_t)invalid;
        uint8_t sync_read[] = {0U, 0U, 1U, 0U, 1U, bad_id};
        uint8_t sync_write[] = {0U, 0U, 1U, 0U, 1U, 0xAAU, bad_id, 0xBBU};
        uint8_t bulk_read[] = {1U, 0U, 0U, 1U, 0U, bad_id, 0U, 0U, 1U, 0U};
        uint8_t bulk_write[] = {1U, 0U, 0U, 1U, 0U, 0xAAU, bad_id, 0U, 0U, 1U, 0U, 0xBBU};
        CHECK(_rejected(0xFEU, 0x82U, sync_read, sizeof(sync_read)), "invalid or duplicate Sync Read ID");
        CHECK(_rejected(0xFEU, 0x83U, sync_write, sizeof(sync_write)), "invalid or duplicate Sync Write ID");
        CHECK(_rejected(0xFEU, 0x92U, bulk_read, sizeof(bulk_read)), "invalid or duplicate Bulk Read ID");
        CHECK(_rejected(0xFEU, 0x93U, bulk_write, sizeof(bulk_write)), "invalid or duplicate Bulk Write ID");
    }
    for (uint32_t overflow = 0U; overflow < 2U; ++overflow)
    {
        uint8_t quantity = overflow != 0U ? 2U : 0U;
        uint8_t sync_read[] = {0xFFU, 0xFFU, quantity, 0U, 1U};
        uint8_t sync_write[] = {0xFFU, 0xFFU, quantity, 0U, 1U, 0xAAU, 0xBBU};
        uint8_t bulk_read[] = {1U, 0xFFU, 0xFFU, quantity, 0U};
        uint8_t bulk_write[] = {1U, 0xFFU, 0xFFU, quantity, 0U, 0xAAU, 0xBBU};
        CHECK(_rejected(0xFEU, 0x82U, sync_read, sizeof(sync_read)), "Sync Read quantity/range");
        CHECK(_rejected(0xFEU, 0x83U, sync_write, overflow != 0U ? 7U : 5U), "Sync Write quantity/range");
        CHECK(_rejected(0xFEU, 0x92U, bulk_read, sizeof(bulk_read)), "Bulk Read quantity/range");
        CHECK(_rejected(0xFEU, 0x93U, bulk_write, overflow != 0U ? 7U : 5U), "Bulk Write quantity/range");
    }
    return true;
}

/// @brief 验证拒绝不会替换或损坏已经延迟的应答。
/// @return 原始应答在畸形广播之后依然完好时返回 true。
static bool test_pending_preservation(void)
{
    static const uint8_t malformed[] = {1U, 0x90U, 0U, 1U, 0U, 1U, 0x91U, 0U, 1U, 0U};
    static const uint8_t payload[] = {0x12U, 0x34U};
    CHECK(_setup(&_first, 1U, DYNAMIXEL_BAUD_DISABLED, 1500U), "setup pending preservation");
    const uint16_t parameters[2] = {CPU_TO_LE16(0U), CPU_TO_LE16(sizeof(payload))};
    _first.trace.reply_data = payload;
    CHECK(_request(&_first, 1U, DYNAMIXEL_INST_READ,
          (const uint8_t *)(const void *)parameters, sizeof(parameters)), "stage read automatically");
    CHECK(_request(&_first, 0xFEU, 0x92U, malformed, sizeof(malformed)), "feed duplicate Bulk Read");
    CHECK(_first.trace.messages == 1U && _first.trace.sends == 0U, "malformed request has no effects");
    CHECK(dynamixel_on_step(&_first.node, 500U) == 0, "finish old delay");
    CHECK(_first.trace.sends == 1U && _first.trace.length == 13U, "one original reply");
    CHECK(memcmp(&_first.trace.output[9], payload, sizeof(payload)) == 0, "original payload preserved");
    CHECK(_guards(&_first), "pending guards");
    return true;
}

/// @brief 验证合法的字节填充可以往返，而缺失的填充在回调之前就被拒绝。
/// @return 规范字节经解析后完好，畸形字节无法被执行时返回 true。
static bool test_stuffing(void)
{
    static const uint8_t params[] = {0x80U, 0U, 0xFFU, 0xFFU, 0xFDU, 0xFDU, 0x11U};
    union test_word tail = {.value = 0U};
    CHECK(_setup(&_first, 1U, DYNAMIXEL_BAUD_DISABLED, 1500U), "setup stuffing");
    CHECK(_request(&_first, 1U, 0x03U, params, sizeof(params)), "stuffed Write");
    CHECK(_first.trace.messages == 1U && _first.trace.message.len == sizeof(params) - 2U, "unstuffed length");
    CHECK(memcmp(_first.trace.parameters, &params[2], sizeof(params) - 2U) == 0, "stuffing preserves parameter bytes");
    uint32_t length = _build(&_packet, 1U, 0x03U, params, sizeof(params));
    CHECK(length == sizeof(params) + 11U, "exactly one stuff byte");
    (void)memmove(&_packet.bytes[13], &_packet.bytes[15], length - 15U);
    length -= 2U;
    _packet.view.length = CPU_TO_LE16((uint16_t)(length - 7U));
    tail.value = CPU_TO_LE16(_crc(_packet.bytes, length - 2U));
    (void)memcpy(&_packet.bytes[length - 2U], tail.bytes, sizeof(tail));
    CHECK(dynamixel_on_recv(&_first.node, _packet.bytes, length) == 0, "missing-stuff packet ingested");
    CHECK(_first.trace.messages == 1U && _first.trace.sends == 0U, "missing stuffing rejected");
    CHECK(_request(&_first, 1U, 0x05U, NULL, 0U), "recover after stuffing rejection");
    CHECK(_first.trace.messages == 2U, "stuffing recovery callback");
    return true;
}

/// @brief 在每一种两段切分上遍历短的填充模式，并拒绝畸形尾部。
/// @return 解码字节与原始一致，被拒绝的尾部仍能恢复时返回 true。
static bool test_stuffing_spans(void)
{
    static const uint8_t alphabet[] = {0x00U, 0xFFU, 0xFDU};
    static const uint8_t repeated[] = {0U, 0U, 0xFFU, 0xFFU, 0xFDU, 0xFFU, 0xFFU, 0xFDU};
    uint8_t params[10] = {0U};
    uint32_t combinations = 1U;
    CHECK(_setup(&_first, 1U, DYNAMIXEL_BAUD_DISABLED, 1500U), "setup span compaction");
    _first.trace.status = -EINVAL;

    for (uint32_t length = 1U; length <= sizeof(params) - 2U; ++length)
    {
        combinations *= sizeof(alphabet);
        for (uint32_t value = 0U; value < combinations; ++value)
        {
            uint32_t digits = value;
            for (uint32_t i = 0U; i < length; ++i)
            {
                params[i + 2U] = alphabet[digits % sizeof(alphabet)];
                digits /= sizeof(alphabet);
            }
            const uint32_t wire_length = _build(&_packet, 1U, DYNAMIXEL_INST_WRITE,
                                                 params, length + 2U);
            CHECK(wire_length <= DYNAMIXEL_BUFFER_SIZE, "short pattern fits RX");
            for (uint32_t split = 0U; split <= wire_length; ++split)
            {
                const uint32_t messages = _first.trace.messages;
                CHECK(dynamixel_on_recv(&_first.node, _packet.bytes, split) == 0,
                      "span prefix accepted");
                CHECK(_first.trace.messages == messages + (split == wire_length ? 1U : 0U),
                      "only complete frames reach callback");
                CHECK(dynamixel_on_recv(&_first.node, &_packet.bytes[split], wire_length - split) == 0,
                      "span suffix accepted");
                CHECK(_first.trace.messages == messages + 1U &&
                      _first.trace.message.member_address == 0U &&
                      _first.trace.message.len == length &&
                      memcmp(_first.trace.parameters, &params[2], length) == 0,
                      "every pattern and split preserves address, length and bytes");
                CHECK(_first.node.index == 0U && _first.trace.sends == 0U,
                      "span parsing completes without residual bytes or reply");
            }
        }
        CHECK(_guards(&_first), "span enumeration guards");
    }

    for (uint32_t malformed = 0U; malformed < 2U; ++malformed)
    {
        uint32_t length = _build(&_packet, 1U, DYNAMIXEL_INST_WRITE, repeated, sizeof(repeated));
        const uint32_t messages = _first.trace.messages;
        if (malformed == 0U)
        {
            --length;
        }
        else
        {
            _packet.bytes[length - 3U] = 0x11U;
        }
        _packet.view.length = CPU_TO_LE16((uint16_t)(length - 7U));
        const union test_word crc = {.value = CPU_TO_LE16(_crc(_packet.bytes, length - 2U))};
        (void)memcpy(&_packet.bytes[length - 2U], crc.bytes, sizeof(crc));
        CHECK(dynamixel_on_recv(&_first.node, _packet.bytes, length) == 0,
              "CRC-valid malformed stuffing ingested");
        CHECK(_first.trace.messages == messages && _first.trace.sends == 0U,
              "bad tail after a valid span cannot reach callback or reply");
        CHECK(_request(&_first, 1U, DYNAMIXEL_INST_ACTION, NULL, 0U),
              "recover immediately after malformed tail");
        CHECK(_first.trace.messages == messages + 1U, "recovery callback once");
    }
    return _guards(&_first);
}

/// @brief 在无关 RX 片段超时的同时，比较粗粒度与单微秒两种调度方式。
/// @return 流逝时间的分片方式不改变应答时序，也不改变零步进状态时返回 true。
static bool test_elapsed_partition(void)
{
    static const uint8_t params[] = {0x80U, 0U, 1U, 0U, 1U, 5U, 9U};
    static const uint8_t noise[] = {0x12U, 0xFFU};
    for (uint32_t scenario = 0U; scenario < sizeof(noise); ++scenario)
    {
        CHECK(_setup(&_first, 1U, DYNAMIXEL_BAUD_9600, 3000U), "setup coarse elapsed");
        CHECK(_setup(&_second, 1U, DYNAMIXEL_BAUD_9600, 3000U), "setup fine elapsed");
        CHECK(_request(&_first, 0xFEU, 0x82U, params, sizeof(params)), "coarse Sync Read");

        CHECK(dynamixel_on_recv(&_first.node, &noise[scenario], 1U) == 0, "coarse noise");
        CHECK(_request(&_second, 0xFEU, 0x82U, params, sizeof(params)), "fine Sync Read");

        CHECK(dynamixel_on_recv(&_second.node, &noise[scenario], 1U) == 0, "fine noise");
        struct dynamixel saved = _second.node;
        CHECK(dynamixel_on_step(&_second.node, 0U) == 0, "zero elapsed");
        CHECK(memcmp(&saved, &_second.node, sizeof(saved)) == 0, "zero elapsed is a complete no-op");
        _active_trace = &_first.trace;
        CHECK(dynamixel_on_step(&_first.node, 3500U) == 0, "coarse 3500 us");
        _active_trace = &_second.trace;
        for (uint32_t tick = 0U; tick < 3500U; ++tick)
        {
            CHECK(dynamixel_on_step(&_second.node, 1U) == 0, "fine 1 us");
        }
        CHECK(_first.trace.sends == _second.trace.sends, "coarse/fine send count at boundary");
        for (uint32_t tick = 0U; tick < 10000U; ++tick)
        {
            _active_trace = &_first.trace;
            CHECK(dynamixel_on_step(&_first.node, 1U) == 0, "continue coarse fixture");
            _active_trace = &_second.trace;
            CHECK(dynamixel_on_step(&_second.node, 1U) == 0, "continue fine fixture");
            CHECK(_first.trace.sends == _second.trace.sends, "coarse/fine exact send tick");
        }
        CHECK(_first.trace.sends == 1U, "first group reply sent once after its RDT");
        CHECK(_first.trace.length == _second.trace.length &&
              memcmp(_first.trace.output, _second.trace.output, _first.trace.length) == 0,
              "coarse/fine identical wire result");
    }
    return true;
}

/// @brief 确保 ID 零与 ID 不会选中同一个广播 Ping 发送时刻。
/// @return 两个独立实例最终在不同时刻应答时返回 true。
static bool test_ping_zero(void)
{
    uint32_t first_time = 0U;
    uint32_t second_time = 0U;
    CHECK(_setup(&_first, 0U, DYNAMIXEL_BAUD_1000000, 1500U), "setup Ping ID zero");
    CHECK(_setup(&_second, 1U, DYNAMIXEL_BAUD_1000000, 1500U), "setup Ping ID one");
    CHECK(_request(&_first, 0xFEU, 0x01U, NULL, 0U), "Ping ID zero");
    CHECK(_request(&_second, 0xFEU, 0x01U, NULL, 0U), "Ping ID one");
    for (uint32_t tick = 1U; tick <= 800000U; ++tick)
    {
        _active_trace = &_first.trace;
        CHECK(dynamixel_on_step(&_first.node, 1U) == 0, "step ID zero");
        _active_trace = &_second.trace;
        CHECK(dynamixel_on_step(&_second.node, 1U) == 0, "step ID one");
        if ((first_time == 0U) && (_first.trace.sends != 0U))
        {
            first_time = tick;
        }
        if ((second_time == 0U) && (_second.trace.sends != 0U))
        {
            second_time = tick;
        }
        if ((first_time != 0U) && (second_time != 0U))
        {
            break;
        }
    }
    CHECK(first_time != 0U && second_time != 0U, "both Ping responders make progress");
    CHECK(first_time != second_time, "ID zero and ID one use distinct Ping slots");
    CHECK(_first.trace.sends == 1U && _second.trace.sends == 1U, "one Ping each");
    return true;
}

/// @brief 确保重复的以及更早的前驱 Status 包不会让应答调度倒退。
/// @return Ping 与组应答的推进边界都单调前进时返回 true。
static bool test_predecessor_frontier(void)
{
    static const uint8_t status[] = {0U};
    static const uint8_t params[] = {0x80U, 0U, 1U, 0U, 2U, 4U, 6U};
    for (uint32_t group = 0U; group < 2U; ++group)
    {
        CHECK(_setup(&_first, 6U, DYNAMIXEL_BAUD_1000000, 1500U), "setup predecessor frontier");
        if (group == 0U)
        {
            CHECK(_request(&_first, 0xFEU, 0x01U, NULL, 0U), "start Ping scheduler");
        }
        else
        {
            CHECK(_request(&_first, 0xFEU, 0x82U, params, sizeof(params)), "start group scheduler");

        }
        CHECK(_request(&_first, 4U, 0x55U, status, sizeof(status)), "hear newer predecessor");
        if (group == 0U)
        {
            CHECK(dynamixel_on_step(&_first.node, 100U) == 0,
                  "consume part of Ping's re-anchored wait");
            const uint32_t remaining = _first.node.pending_us;
            CHECK(_first.trace.sends == 0U && remaining != 0U,
                  "Ping response remains deferred");
            CHECK(_request(&_first, 2U, 0x55U, status, sizeof(status)),
                  "hear older Ping predecessor");
            CHECK(_first.node.pending_us == remaining,
                  "older Ping predecessor does not rewind wait");
            CHECK(_request(&_first, 4U, 0x55U, status, sizeof(status)),
                  "hear duplicate Ping predecessor");
            CHECK(_first.node.pending_us == remaining,
                  "duplicate Ping predecessor does not rewind wait");
            CHECK(dynamixel_on_step(&_first.node, UINT32_MAX) == 0,
                  "finish Ping scheduler");
        }
        else
        {
            CHECK(dynamixel_on_step(&_first.node, 100U) == 0,
                  "out-of-order group predecessor does not release reply");
            CHECK(_first.trace.sends == 0U && _first.node.pending_us == 0U,
                  "group waits for the next listed member without baud spacing");
            CHECK(_request(&_first, 2U, 0x55U, status, sizeof(status)),
                  "hear first listed predecessor");
            CHECK(_first.trace.sends == 0U && _first.node.broadcast_next_index == 1U,
                  "first predecessor advances the group frontier");
            CHECK(_request(&_first, 2U, 0x55U, status, sizeof(status)),
                  "hear duplicate first predecessor");
            CHECK(_first.node.broadcast_next_index == 1U,
                  "duplicate group predecessor does not advance twice");
            CHECK(_request(&_first, 4U, 0x55U, status, sizeof(status)),
                  "hear next listed predecessor");
            CHECK(_first.node.broadcast_next_index == 2U,
                  "next predecessor releases the local group slot");
            CHECK(_request(&_first, 4U, 0x55U, status, sizeof(status)),
                  "hear duplicate next predecessor");
            CHECK(_first.node.broadcast_next_index == 2U,
                  "duplicate next predecessor leaves the frontier unchanged");
            CHECK(dynamixel_on_step(&_first.node, 1U) == 0,
                  "send after all listed predecessors");
        }
        CHECK(_first.trace.sends == 1U, "one response after valid predecessor sequence");
        CHECK(_guards(&_first), "monotone scheduler guards");
    }
    return true;
}
/// @brief 确保在流量持续到来时，按声明长度的排空不会推迟恢复。
/// @return 被截断的外部 Status 封套总是被放弃时返回 true。
static bool test_broadcast_drain_deadline(void)
{
    uint8_t envelope[12];
    CHECK(_setup(&_first, 7U, DYNAMIXEL_BAUD_1000000, 1500U), "setup drain deadline");
    (void)memset(envelope, 0, sizeof(envelope));
    envelope[0] = 0xFFU; envelope[1] = 0xFFU; envelope[2] = 0xFDU;
    envelope[3] = 0x00U; envelope[4] = 0xFEU;
    envelope[5] = 0xFFU; envelope[6] = 0xFFU; /* declares the largest wire length */
    envelope[7] = 0x55U;
    _active_trace = &_first.trace;
    CHECK(dynamixel_on_recv(&_first.node, envelope, sizeof(envelope)) == 0,
          "ingest truncated broadcast status");
    CHECK(_first.node.rx_skip != 0U, "declared drain is armed");

    /* 持续的字节流不得反复重置排空的截止时间。 */
    for (uint32_t tick = 0U; tick < 400U; ++tick)
    {
        const uint8_t trickle = 0x00U;
        _active_trace = &_first.trace;
        CHECK(dynamixel_on_recv(&_first.node, &trickle, 1U) == 0, "trickle drain byte");
        CHECK(dynamixel_on_step(&_first.node, 100U) == 0, "advance past the deadline");
        if (_first.node.rx_skip == 0U)
        {
            break;
        }
    }
    CHECK(_first.node.rx_skip == 0U, "sustained traffic cannot extend the drain");

    /* 排空被放弃之后，从机必须正常应答。 */
    CHECK(_request(&_first, 7U, DYNAMIXEL_INST_PING, NULL, 0U), "recover with Ping");
    CHECK(_first.node.pending, "recovered Ping is answered automatically");
    CHECK(dynamixel_on_step(&_first.node, 1000U) == 0, "flush recovered reply");
    CHECK(_first.trace.sends == 1U, "recovered slave answers");
    CHECK(_first.trace.length == 14U, "recovered reply is a Ping status");
    CHECK(_guards(&_first), "drain deadline guards");
    return true;
}

/// @brief 确保广播 Ping 的时隙调度绝不超出配置的上限。
/// @return 即使 Return Delay Time 已饱和，发送仍发生在上限之内时返回 true。
static bool test_ping_delay_cap(void)
{
    const struct dynamixel_config config = {
        .id = 0U, .model_number = 0x1234U, .firmware_version = 0x56U,
        .timeout = 0U, .baud = DYNAMIXEL_BAUD_1000000,
        .return_delay_us = DYNAMIXEL_BACKOFF_MAX_US,
        .on_send = _send
    };
    CHECK(_setup(&_first, 0U, DYNAMIXEL_BAUD_1000000, 0U), "setup Ping delay cap");
    (void)memset(&_first, 0, sizeof(_first));
    (void)memset(_first.before, 0xC3, sizeof(_first.before));
    (void)memset(_first.after, 0xA5, sizeof(_first.after));
    _active_trace = &_first.trace;
    CHECK(dynamixel_init(&_first.node, &config) == 0, "initialize saturated instance");
    CHECK(_first.node.broadcast_base_us == DYNAMIXEL_BACKOFF_MAX_US,
          "saturated Return Delay Time reaches the cap");

    CHECK(_request(&_first, 0xFEU, DYNAMIXEL_INST_PING, NULL, 0U), "broadcast Ping ID zero");
    CHECK(_first.node.pending_us != 0U, "ID zero broadcast Ping is deferred");
    CHECK(_first.node.pending_us <= DYNAMIXEL_BACKOFF_MAX_US,
          "staged broadcast Ping delay respects the cap");

    /* 走完整个调度过程；它必须在不越过上限的前提下发出。 */
    uint32_t waited = 0U;
    while (_first.node.pending && (waited <= DYNAMIXEL_BACKOFF_MAX_US))
    {
        _active_trace = &_first.trace;
        CHECK(dynamixel_on_step(&_first.node, 1000U) == 0, "advance Ping scheduler");
        waited += 1000U;
    }
    CHECK(!_first.node.pending, "saturated broadcast Ping is eventually sent");
    CHECK(_first.trace.sends == 1U, "one Ping response");
    CHECK(waited <= DYNAMIXEL_BACKOFF_MAX_US, "response emitted within the cap");
    CHECK(_guards(&_first), "Ping delay cap guards");
    return true;
}
#endif

#if DYNAMIXEL_BUFFER_SIZE == 65542U
/// @brief 演练超出旧 uint16 帧下标上限的接收长度取值。
/// @return 最大的线上帧完好到达回调并能恢复时返回 true。
static bool test_maximum_receive(void)
{
    const uint32_t lengths[] = {65525U, 65526U, 65527U, 65531U, 65532U};
    (void)memset(_payload, 0xAA, sizeof(_payload));
    _payload[0] = 0U;
    _payload[1] = 0U;
    CHECK(_setup(&_first, 1U, DYNAMIXEL_BAUD_DISABLED, 1500U), "setup maximum receive");
    for (uint32_t test = 0U; test < sizeof(lengths) / sizeof(lengths[0]); ++test)
    {
        uint32_t length = _build(&_packet, 1U, 0x03U, _payload, lengths[test]);
        CHECK(length == lengths[test] + 10U, "large frame wire length");
        _active_trace = &_first.trace;
        CHECK(dynamixel_on_recv(&_first.node, _packet.bytes, 65528U) == 0, "large frame prefix");
        CHECK(_first.trace.messages == test, "large frame prefix is incomplete");
        CHECK(dynamixel_on_recv(&_first.node, &_packet.bytes[65528U], length - 65528U) == 0,
              "large frame final bytes");
        CHECK(_first.trace.messages == test + 1U, "large frame callback once");
        CHECK(_first.trace.message.len == lengths[test] - 2U, "large unstuffed message length");
        CHECK(memcmp(_first.trace.parameters, &_payload[2], lengths[test] - 2U) == 0,
              "large request payload preserved");
    }
    CHECK(_guards(&_first), "maximum receive guards");
    CHECK(_request(&_first, 1U, 0x05U, NULL, 0U), "small packet after maximum frame");
    CHECK(_first.trace.messages == sizeof(lengths) / sizeof(lengths[0]) + 1U,
          "receive recovery after 65542-byte packet");
    CHECK(_request(&_first, 1U, 0xFDU, _payload, 65532U),
          "maximum length followed by unknown FD instruction");
    CHECK(_first.trace.messages == sizeof(lengths) / sizeof(lengths[0]) + 1U,
          "unknown instruction does not reach application");
    CHECK(dynamixel_on_step(&_first.node, 500U) == 0, "flush unknown instruction response");
    CHECK(_first.trace.sends == 1U && _first.trace.length == 11U &&
          _first.trace.output[8] == DYNAMIXEL_ERROR_INSTRUCTION,
          "length bytes FF FF never participate in stuffing with instruction FD");
    for (uint32_t i = 2U; i < 49148U; ++i)
    {
        _payload[i] = (i - 2U) % 3U == 2U ? 0xFDU : 0xFFU;
    }
    const uint32_t messages = _first.trace.messages;
    CHECK(_request(&_first, 1U, DYNAMIXEL_INST_WRITE, _payload, 49148U),
          "receive 65540-byte packet with 16382 stuffing bytes");
    CHECK(_first.trace.messages == messages + 1U && _first.trace.message.len == 49146U &&
          memcmp(_first.trace.parameters, &_payload[2], 49146U) == 0,
          "dense stuffing preserves the entire large payload");
    CHECK(_guards(&_first), "dense stuffing receive guards");
    return true;
}
#endif

/// @brief 针对所选缓冲区大小运行独立的协议回归矩阵。
/// @return 全部用例通过返回零，否则返回一。
int main(void)
{
    static const struct
    {
        const char *name;
        bool (*run)(void);
    } tests[] = {
        {"golden_and_minimum", test_golden},
        {"read_uint16_domain", test_read_lengths},
        {"read_stuffing_boundary", test_read_stuffing_boundary},
#if DYNAMIXEL_BUFFER_SIZE >= 32U
        {"ordinary_groups", test_groups},
        {"group_receive_capacity", test_group_capacity},
        {"group_rejection_and_recovery", test_group_errors},
        {"pending_preservation", test_pending_preservation},
        {"canonical_stuffing", test_stuffing},
        {"stuffing_spans_and_splits", test_stuffing_spans},
        {"elapsed_partition", test_elapsed_partition},
        {"broadcast_ping_id_zero", test_ping_zero},
        {"predecessor_frontier", test_predecessor_frontier},
        {"broadcast_drain_deadline", test_broadcast_drain_deadline},
        {"ping_delay_cap", test_ping_delay_cap},
#endif
#if DYNAMIXEL_BUFFER_SIZE == 65542U
        {"maximum_receive", test_maximum_receive},
#endif
    };
    uint32_t failures = 0U;
    printf("DYNAMIXEL independent protocol regression: buffer=%u assert=%u\n",
           (unsigned)DYNAMIXEL_BUFFER_SIZE, (unsigned)DYNAMIXEL_ASSERT_MODE);
    for (uint32_t i = 0U; i < sizeof(tests) / sizeof(tests[0]); ++i)
    {
        printf("  %s: ", tests[i].name);
        (void)fflush(stdout);
        if (!tests[i].run())
        {
            ++failures;
            continue;
        }
        printf("PASS\n");
    }
    printf("Independent regression failures: %u\n", (unsigned)failures);
    return failures == 0U ? 0 : 1;
}
