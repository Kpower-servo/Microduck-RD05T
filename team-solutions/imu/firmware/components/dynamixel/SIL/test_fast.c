/// @file test_fast.c
/// @brief 独立的 Protocol 2.0 Fast Read 链与流式接收回归测试。

#include "compat.h"
#include "dynamixel.h"
#include "base.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define FAST_ASSERT(cond, text) do { \
    if (!(cond)) { printf("  FAIL: fast %s (line %d)\n", (text), __LINE__); return false; } \
} while (0)

#define FAST_NODE_COUNT 3U
#define FAST_DATA_CAPACITY 128U
#define FAST_WIRE_CAPACITY 1024U

#pragma pack(push, 1)
union fast_test_packet
{
    uint8_t bytes[FAST_WIRE_CAPACITY];
    struct
    {
        uint8_t header[4];
        uint8_t id;
        uint16_t length;
        uint8_t instruction;
        uint8_t parameters[FAST_WIRE_CAPACITY - 8U];
    };
};
#pragma pack(pop)

_Static_assert(sizeof(union fast_test_packet) == FAST_WIRE_CAPACITY,
               "Fast test packet size");
_Static_assert(offsetof(union fast_test_packet, length) == 5U,
               "Fast test length offset");
_Static_assert(offsetof(union fast_test_packet, parameters) == 8U,
               "Fast test parameter offset");

static const uint8_t _fast_ids[FAST_NODE_COUNT] = {3U, 7U, 4U};
static struct dynamixel _fast_nodes[FAST_NODE_COUNT];
static struct
{
    union fast_test_packet request;
    union fast_test_packet expected;
    uint32_t request_len;
    uint32_t expected_len;
    uint32_t segment_offset[FAST_NODE_COUNT];
    uint32_t segment_len[FAST_NODE_COUNT];
    uint16_t data_len[FAST_NODE_COUNT];
    uint8_t data[FAST_NODE_COUNT][FAST_DATA_CAPACITY];
    uint8_t error[FAST_NODE_COUNT];
    bool suppress_second;
    uint8_t count;
    struct
    {
        uint8_t bytes[DYNAMIXEL_BUFFER_SIZE];
        uint32_t len;
        uint32_t sends;
        uint32_t messages;
        error_t callback_result;
    } node[FAST_NODE_COUNT];
} _fast_test;

/// @brief 用独立的逐位方式计算 Protocol 2.0 CRC16。
/// @param data [in] 本次调用期间借用的字节。
/// @param len [in] 输入字节数。
/// @return 初值为零、多项式为 0x8005 的 CRC16。
static uint16_t _fast_crc(const uint8_t *data, uint32_t len)
{
    uint16_t crc = 0U;
    for (uint32_t i = 0U; i < len; ++i)
    {
        crc = (uint16_t)(crc ^ ((uint16_t)data[i] << 8U));
        for (uint8_t bit = 0U; bit < 8U; ++bit)
        {
            const bool high = (crc & 0x8000U) != 0U;
            crc = (uint16_t)(crc << 1U);
            if (high)
            {
                crc = (uint16_t)(crc ^ 0x8005U);
            }
        }
    }
    return crc;
}

/// @brief 捕获第一个模拟设备的线上片段。
/// @param data [in] 本次回调期间借用的线上字节。
/// @param len [in] 线上片段长度，单位字节。
static void _fast_send_first(const void *data, uint32_t len)
{
    _fast_test.node[0].sends++;
    _fast_test.node[0].len = len;
    if (len <= sizeof(_fast_test.node[0].bytes))
    {
        (void)memcpy(_fast_test.node[0].bytes, data, len);
    }
}

/// @brief 捕获第二个模拟设备的线上片段。
/// @param data [in] 本次回调期间借用的线上字节。
/// @param len [in] 线上片段长度，单位字节。
static void _fast_send_second(const void *data, uint32_t len)
{
    _fast_test.node[1].sends++;
    _fast_test.node[1].len = len;
    if (len <= sizeof(_fast_test.node[1].bytes))
    {
        (void)memcpy(_fast_test.node[1].bytes, data, len);
    }
}

/// @brief 捕获第三个模拟设备的线上片段。
/// @param data [in] 本次回调期间借用的线上字节。
/// @param len [in] 线上片段长度，单位字节。
static void _fast_send_third(const void *data, uint32_t len)
{
    _fast_test.node[2].sends++;
    _fast_test.node[2].len = len;
    if (len <= sizeof(_fast_test.node[2].bytes))
    {
        (void)memcpy(_fast_test.node[2].bytes, data, len);
    }
}

/// @brief 在同步派发期间填充精确的 Fast 控制表范围。
/// @param self [in,out] 发起调用的夹具节点，无 API 重入。
/// @param request [in] 不可变的描述符，带有可写输出存储，仅在本次回调期间有效。
/// @return 原始协议状态；负的 errno 表示抑制本次应答。
static error_t _fast_read(dynamixel_t self, const struct dynamixel_read *request)
{
    const size_t node = (size_t)(self - _fast_nodes);
    static const uint16_t addresses[FAST_NODE_COUNT] = {0x0084U, 0x007CU, 0x0092U};
    const uint16_t expected_address = self->instruction == DYNAMIXEL_INST_FAST_BULK_READ
        ? addresses[node] : 0x0084U;
    _fast_test.node[node].messages++;
    if ((self->member_index != node) || (request->length != _fast_test.data_len[node]) ||
        (request->addr != expected_address))
    {
        _fast_test.node[node].callback_result = EDOM;
        return -EDOM;
    }
    if (_fast_test.suppress_second && (node == 1U))
    {
        return -EINVAL;
    }
    (void)memcpy(request->data, _fast_test.data[node], request->length);
    return _fast_test.error[node];
}

/// @brief 用独立的线上基准构造一个三设备夹具。
/// @param count [in] 模拟成员数量，从一到三。
/// @param bulk [in] 为真时选择 Fast Bulk Read，否则选择 Fast Sync Read。
/// @param lengths [in] 三个由调用方持有的应答长度，单位字节。
/// @param data [in] 三个由调用方持有的应答字节数组。
/// @param errors [in] 三个由调用方持有的原始协议错误字节。
/// @return 每个设备都初始化成功时返回 true。
static bool _fast_prepare(uint8_t count, bool bulk, const uint16_t *lengths,
                          const uint8_t data[FAST_NODE_COUNT][FAST_DATA_CAPACITY],
                          const uint8_t *errors)
{
    uint32_t request_end = 8U;
    uint32_t response_end = 8U;
    uint32_t total_body = 1U;
    const uint8_t header[4] = {0xFFU, 0xFFU, 0xFDU, 0x00U};

    (void)memset(&_fast_test, 0, sizeof(_fast_test));
    _fast_test.count = count;
    for (uint8_t i = 0U; i < count; ++i)
    {
        struct dynamixel_config config = {
            .id = _fast_ids[i], .model_number = 0x04B0U,
            .firmware_version = 0x34U, .timeout = 2000U,
            .baud = DYNAMIXEL_BAUD_1000000, .return_delay_us = 500U,
            .on_send = _fast_send_first, .on_read = _fast_read
        };
        if (i == 1U)
        {
            config.on_send = _fast_send_second;
        }
        if (i == 2U)
        {
            config.on_send = _fast_send_third;
        }
        FAST_ASSERT(lengths[i] <= FAST_DATA_CAPACITY, "fixture data capacity");
        FAST_ASSERT(dynamixel_init(&_fast_nodes[i], &config) == 0, "init");
        _fast_test.data_len[i] = lengths[i];
        _fast_test.error[i] = errors[i];
        (void)memcpy(_fast_test.data[i], data[i], lengths[i]);
        total_body += (uint32_t)lengths[i] + 4U;
    }

    (void)memcpy(_fast_test.request.header, header, sizeof(header));
    _fast_test.request.id = 0xFEU;
    _fast_test.request.instruction = bulk ? 0x9AU : 0x8AU;
    if (!bulk)
    {
        const uint16_t address = CPU_TO_LE16(0x0084U);
        const uint16_t size = CPU_TO_LE16(lengths[0]);
        (void)memcpy(&_fast_test.request.bytes[request_end], &address, sizeof(address));
        (void)memcpy(&_fast_test.request.bytes[request_end + 2U], &size, sizeof(size));
        request_end += 4U;
    }
    for (uint8_t i = 0U; i < count; ++i)
    {
        _fast_test.request.bytes[request_end++] = _fast_ids[i];
        if (bulk)
        {
            static const uint16_t addresses[FAST_NODE_COUNT] = {0x0084U, 0x007CU, 0x0092U};
            const uint16_t address = CPU_TO_LE16(addresses[i]);
            const uint16_t size = CPU_TO_LE16(lengths[i]);
            (void)memcpy(&_fast_test.request.bytes[request_end], &address, sizeof(address));
            (void)memcpy(&_fast_test.request.bytes[request_end + 2U], &size, sizeof(size));
            request_end += 4U;
        }
    }
    _fast_test.request.length = CPU_TO_LE16((uint16_t)(request_end - 5U));
    {
        const uint16_t crc = CPU_TO_LE16(_fast_crc(_fast_test.request.bytes, request_end));
        (void)memcpy(&_fast_test.request.bytes[request_end], &crc, sizeof(crc));
    }
    _fast_test.request_len = request_end + 2U;

    (void)memcpy(_fast_test.expected.header, header, sizeof(header));
    _fast_test.expected.id = 0xFEU;
    _fast_test.expected.length = CPU_TO_LE16((uint16_t)total_body);
    _fast_test.expected.instruction = 0x55U;
    for (uint8_t i = 0U; i < count; ++i)
    {
        uint16_t crc;
        _fast_test.segment_offset[i] = (i == 0U) ? 0U : response_end;
        _fast_test.expected.bytes[response_end++] = errors[i];
        _fast_test.expected.bytes[response_end++] = _fast_ids[i];
        if (U8_GET_FIELD(errors[i], 1U, 7U) != 0U)
        {
            (void)memset(&_fast_test.expected.bytes[response_end], 0, lengths[i]);
        }
        else
        {
            (void)memcpy(&_fast_test.expected.bytes[response_end], data[i], lengths[i]);
        }
        response_end += lengths[i];
        crc = CPU_TO_LE16(_fast_crc(_fast_test.expected.bytes, response_end));
        (void)memcpy(&_fast_test.expected.bytes[response_end], &crc, sizeof(crc));
        response_end += 2U;
        _fast_test.segment_len[i] = response_end - _fast_test.segment_offset[i];
    }
    _fast_test.expected_len = response_end;
    return true;
}

/// @brief 按选定的字节切分点，把请求投递给每个模拟设备。
/// @param split [in] 第一个片段中的字节数。
/// @return 每个成员的回调都恰好接受一个请求时返回 true。
static bool _fast_start(uint32_t split)
{
    FAST_ASSERT(split <= _fast_test.request_len, "request split in range");
    for (uint8_t i = 0U; i < _fast_test.count; ++i)
    {
        FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[i], _fast_test.request.bytes, split) == 0,
                    "request first fragment");
        FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[i], &_fast_test.request.bytes[split],
                    _fast_test.request_len - split) == 0, "request final fragment");
        FAST_ASSERT(_fast_test.node[i].messages == 1U, "one member callback");
        FAST_ASSERT(_fast_test.node[i].callback_result == 0, "normalized callback accepted");
        FAST_ASSERT(_fast_nodes[i].pending_us == ((i == 0U) ? 500U : 0U),
                    "only the first Fast member arms RDT");
        FAST_ASSERT(dynamixel_on_step(&_fast_nodes[i], 0U) == 0, "zero step");
        FAST_ASSERT(_fast_test.node[i].sends == 0U, "zero step does not transmit");
    }
    return true;
}

/// @brief 用选定的分块长度发送并路由每一个链分段。
/// @param chunk [in] 每次接收调用中的最大应答字节数。
/// @return 每个线上片段都与独立的聚合基准一致时返回 true。
static bool _fast_finish(uint32_t chunk)
{
    for (uint8_t i = 0U; i < _fast_test.count; ++i)
    {
        /* 一微秒的推进只会驱动一个零延迟应答；它不是 RDT。 */
        FAST_ASSERT(dynamixel_on_step(&_fast_nodes[i], (i == 0U) ? 500U : 1U) == 0,
                    "reply delay expires");
        FAST_ASSERT(_fast_test.node[i].sends == 1U, "one wire fragment per node");
        FAST_ASSERT(_fast_test.node[i].len == _fast_test.segment_len[i], "fragment length");
        FAST_ASSERT(memcmp(_fast_test.node[i].bytes,
                    &_fast_test.expected.bytes[_fast_test.segment_offset[i]],
                    _fast_test.segment_len[i]) == 0, "aggregate fragment bytes and CRC");
        for (uint8_t next = 0U; next < _fast_test.count; ++next)
        {
            const uint32_t expected_sends = (next < i) ? 1U : 0U;
            uint32_t offset = 0U;
            if (next == i)
            {
                continue;
            }
            while (offset < _fast_test.node[i].len)
            {
                const uint32_t remaining = _fast_test.node[i].len - offset;
                const uint32_t take = (remaining < chunk) ? remaining : chunk;
                FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[next],
                            &_fast_test.node[i].bytes[offset], take) == 0,
                            "response stream fragment");
                FAST_ASSERT(_fast_test.node[next].sends == expected_sends,
                            "raw receive neither replies twice nor bypasses next delay");
                offset += take;
            }
            FAST_ASSERT(dynamixel_on_step(&_fast_nodes[next], 0U) == 0,
                        "zero step after predecessor");
            FAST_ASSERT(_fast_test.node[next].sends == expected_sends,
                        "zero step cannot transmit a raw suffix or next fragment");
        }
    }
    for (uint8_t i = 0U; i < _fast_test.count; ++i)
    {
        FAST_ASSERT(dynamixel_on_step(&_fast_nodes[i], UINT32_MAX) == 0,
                    "large step after chain");
        FAST_ASSERT(_fast_test.node[i].sends == 1U, "no duplicate chain fragment");
        FAST_ASSERT(_fast_test.node[i].messages == 1U, "status fragments are not requests");
    }
    return true;
}

/// @brief 校验官方三设备示例以及每一种请求/响应切分组合。
/// @return 所有字面量线上向量和分片用例都通过时返回 true。
static bool _fast_vectors(void)
{
    static const uint8_t sync_data[FAST_NODE_COUNT][FAST_DATA_CAPACITY] = {
        {0xA6U, 0U, 0U, 0U}, {0x1FU, 0x08U, 0U, 0U}, {0xFFU, 0x03U, 0U, 0U}
    };
    static const uint8_t bulk_data[FAST_NODE_COUNT][FAST_DATA_CAPACITY] = {
        {0xA6U, 0U, 0U, 0U}, {0xA5U, 0x01U}, {0x1FU}
    };
    static const uint16_t sync_lengths[FAST_NODE_COUNT] = {4U, 4U, 4U};
    static const uint16_t bulk_lengths[FAST_NODE_COUNT] = {4U, 2U, 1U};
    static const uint8_t errors[FAST_NODE_COUNT] = {0U, 0U, 0U};
    static const uint8_t sync_request[] = {
        0xFFU, 0xFFU, 0xFDU, 0U, 0xFEU, 0x0AU, 0U, 0x8AU,
        0x84U, 0U, 4U, 0U, 3U, 7U, 4U, 0x20U, 0xF2U
    };
    static const uint8_t sync_status[] = {
        0xFFU, 0xFFU, 0xFDU, 0U, 0xFEU, 0x19U, 0U, 0x55U,
        0U, 3U, 0xA6U, 0U, 0U, 0U, 0x84U, 0x08U,
        0U, 7U, 0x1FU, 0x08U, 0U, 0U, 0x16U, 0xCAU,
        0U, 4U, 0xFFU, 0x03U, 0U, 0U, 0xD1U, 0x9EU
    };
    static const uint8_t bulk_request[] = {
        0xFFU, 0xFFU, 0xFDU, 0U, 0xFEU, 0x12U, 0U, 0x9AU,
        3U, 0x84U, 0U, 4U, 0U, 7U, 0x7CU, 0U, 2U, 0U,
        4U, 0x92U, 0U, 1U, 0U, 0xDAU, 0x2DU
    };
    static const uint8_t bulk_status[] = {
        0xFFU, 0xFFU, 0xFDU, 0U, 0xFEU, 0x14U, 0U, 0x55U,
        0U, 3U, 0xA6U, 0U, 0U, 0U, 0x67U, 0xA4U,
        0U, 7U, 0xA5U, 1U, 0x24U, 0x74U,
        0U, 4U, 0x1FU, 0xD9U, 0xC1U
    };

    for (uint8_t kind = 0U; kind < 2U; ++kind)
    {
        const bool bulk = kind != 0U;
        const uint16_t *lengths = bulk ? bulk_lengths : sync_lengths;
        const uint8_t (*data)[FAST_DATA_CAPACITY] = bulk ? bulk_data : sync_data;
        const uint8_t *request = bulk ? bulk_request : sync_request;
        const uint8_t *status = bulk ? bulk_status : sync_status;
        const uint32_t request_len = bulk ? sizeof(bulk_request) : sizeof(sync_request);
        const uint32_t status_len = bulk ? sizeof(bulk_status) : sizeof(sync_status);
        FAST_ASSERT(_fast_prepare(3U, bulk, lengths, data, errors), "official fixture");
        FAST_ASSERT(_fast_test.request_len == request_len &&
                    memcmp(_fast_test.request.bytes, request, request_len) == 0,
                    "eManual request literal");
        FAST_ASSERT(_fast_test.expected_len == status_len &&
                    memcmp(_fast_test.expected.bytes, status, status_len) == 0,
                    "eManual chained CRC literal");
        for (uint32_t split = 0U; split <= request_len; ++split)
        {
            for (uint32_t chunk = 1U; chunk <= 16U; ++chunk)
            {
                FAST_ASSERT(_fast_prepare(3U, bulk, lengths, data, errors), "split fixture");
                FAST_ASSERT(_fast_start(split), "split request");
                FAST_ASSERT(_fast_finish(chunk), "split response");
            }
        }
        for (uint8_t count = 1U; count <= 2U; ++count)
        {
            FAST_ASSERT(_fast_prepare(count, bulk, lengths, data, errors), "short chain fixture");
            FAST_ASSERT(_fast_start(0U), "short chain request");
            FAST_ASSERT(_fast_finish(1U), "short chain response");
        }
    }
    return true;
}

/// @brief 演练类头部的原始负载、错误，以及超出 RX 容量的聚合帧。
/// @return 不存在字节填充且流式链保留全部负载字节时返回 true。
static bool _fast_payloads(void)
{
    uint8_t data[FAST_NODE_COUNT][FAST_DATA_CAPACITY] = {{0U}};
    const uint16_t lengths[FAST_NODE_COUNT] = {128U, 128U, 128U};
    const uint8_t errors[FAST_NODE_COUNT] = {0x80U, 0x04U, 0x87U};
    static const uint8_t pattern[] = {0xFFU, 0xFFU, 0xFDU, 0U, 0xFEU, 0x55U};

    for (uint8_t node = 0U; node < FAST_NODE_COUNT; ++node)
    {
        for (uint16_t i = 0U; i < lengths[node]; ++i)
        {
            data[node][i] = pattern[i % sizeof(pattern)];
        }
    }
    {
        union fast_test_packet nested = {
            .header = {0xFFU, 0xFFU, 0xFDU, 0U}, .id = 3U,
            .length = CPU_TO_LE16(3U), .instruction = 1U, .parameters = {0U}
        };
        const uint16_t crc = CPU_TO_LE16(_fast_crc(nested.bytes, 8U));
        (void)memcpy(&nested.bytes[8], &crc, sizeof(crc));
        (void)memcpy(&data[1][12], nested.bytes, 10U);
        (void)memcpy(&data[2][40], nested.bytes, 10U);
    }
    for (uint8_t kind = 0U; kind < 2U; ++kind)
    {
        FAST_ASSERT(_fast_prepare(3U, kind != 0U, lengths,
                    (const uint8_t (*)[FAST_DATA_CAPACITY])data, errors), "raw payload fixture");
        FAST_ASSERT(_fast_start(1U), "raw payload request");
        FAST_ASSERT(_fast_finish(1U), "raw payload response");
        const uint8_t alerts[FAST_NODE_COUNT] = {0x80U, 0U, 0x80U};
        FAST_ASSERT(_fast_prepare(3U, kind != 0U, lengths,
                    (const uint8_t (*)[FAST_DATA_CAPACITY])data, alerts), "nested packet fixture");
        FAST_ASSERT(_fast_start(0U), "nested packet request");
        FAST_ASSERT(_fast_finish(1U), "raw successor payload never dispatches nested Ping");
    }
    (void)memset(data, 0, sizeof(data));
    FAST_ASSERT(_fast_prepare(3U, true, lengths,
                (const uint8_t (*)[FAST_DATA_CAPACITY])data, errors), "empty error fixture");
    FAST_ASSERT(_fast_start(0U), "empty error request");
    FAST_ASSERT(_fast_finish(7U), "error payload zero padding");
    {
        const uint8_t no_errors[FAST_NODE_COUNT] = {0U, 0U, 0U};
        FAST_ASSERT(_fast_prepare(3U, true, lengths,
                    (const uint8_t (*)[FAST_DATA_CAPACITY])data, no_errors), "exact length fixture");
        FAST_ASSERT(_fast_start(0U), "exact requested lengths supplied");
        FAST_ASSERT(_fast_finish(17U), "exact-width success response");
    }
    return true;
}

/// @brief 拒绝受损的前驱分段，并在新的有效请求上恢复。
/// @return 损坏、截断、成员缺失和超时都保持静默时返回 true。
static bool _fast_failures(void)
{
    static const uint8_t data[FAST_NODE_COUNT][FAST_DATA_CAPACITY] = {
        {0xA6U, 0U, 0U, 0U}, {0x1FU, 0x08U, 0U, 0U}, {0xFFU, 3U, 0U, 0U}
    };
    const uint16_t lengths[FAST_NODE_COUNT] = {4U, 4U, 4U};
    const uint8_t errors[FAST_NODE_COUNT] = {0U, 0U, 0U};

    for (uint32_t mutation = 0U; mutation < 17U; ++mutation)
    {
        uint8_t damaged[16];
        FAST_ASSERT(_fast_prepare(3U, false, lengths, data, errors), "corrupt fixture");
        FAST_ASSERT(_fast_start(0U), "corrupt request");
        (void)memcpy(damaged, _fast_test.expected.bytes, sizeof(damaged));
        if (mutation < sizeof(damaged))
        {
            damaged[mutation] = (uint8_t)(damaged[mutation] ^ 0x01U);
            FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], damaged, sizeof(damaged)) == 0,
                        "damaged predecessor accepted as input");
        }
        FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], 1U) == 0, "invalid prefix step");
        FAST_ASSERT(_fast_test.node[1].sends == 0U, "invalid predecessor never grants slot");
        FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], UINT32_MAX) == 0, "receive timeout expires");
        FAST_ASSERT(_fast_test.node[1].sends == 0U, "timeout does not send isolated suffix");
        FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], _fast_test.request.bytes,
                    _fast_test.request_len) == 0, "new request after abort");
        FAST_ASSERT(_fast_test.node[1].messages == 2U &&
                    _fast_test.node[1].callback_result == 0, "callback recovered after abort");
        FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], _fast_test.expected.bytes, 16U) == 0,
                    "valid predecessor after abort");
        FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], 1U) == 0, "recovered reply delay");
        FAST_ASSERT(_fast_test.node[1].sends == 1U &&
                    _fast_test.node[1].len == 8U &&
                    memcmp(_fast_test.node[1].bytes, &_fast_test.expected.bytes[16], 8U) == 0,
                    "valid chain recovers after malformed prefix");
    }
    for (uint32_t prefix = 0U; prefix < 16U; ++prefix)
    {
        FAST_ASSERT(_fast_prepare(3U, false, lengths, data, errors), "truncated fixture");
        FAST_ASSERT(_fast_start(0U), "truncated request");
        FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], _fast_test.expected.bytes, prefix) == 0,
                    "truncated predecessor bytes");
        FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], 1999U) == 0, "before byte timeout");
        FAST_ASSERT(_fast_test.node[1].sends == 0U, "incomplete predecessor remains silent");
        FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], UINT32_MAX) == 0, "truncated expiry");
        FAST_ASSERT(_fast_test.node[1].sends == 0U, "truncated expiry remains silent");
    }
    {
        uint8_t wrong_id[16];
        uint16_t crc;
        FAST_ASSERT(_fast_prepare(3U, false, lengths, data, errors), "wrong ID fixture");
        FAST_ASSERT(_fast_start(0U), "wrong ID request");
        (void)memcpy(wrong_id, _fast_test.expected.bytes, sizeof(wrong_id));
        wrong_id[9] = 2U;
        crc = CPU_TO_LE16(_fast_crc(wrong_id, 14U));
        (void)memcpy(&wrong_id[14], &crc, sizeof(crc));
        FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], wrong_id, sizeof(wrong_id)) == 0,
                    "wrong member with valid CRC");
        FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], 1U) == 0, "wrong member step");
        FAST_ASSERT(_fast_test.node[1].sends == 0U, "CRC cannot bypass member correlation");
    }
    return true;
}

/// @brief 校验回调抑制、被禁用的钩子，以及共用接收超时的行为。
/// @return 只有前驱校验完成才能放行分片时返回 true。
static bool _fast_timing(void)
{
    static const uint8_t data[FAST_NODE_COUNT][FAST_DATA_CAPACITY] = {
        {0xA6U, 0U, 0U, 0U}, {0x1FU, 0x08U, 0U, 0U}, {0xFFU, 3U, 0U, 0U}
    };
    const uint16_t lengths[FAST_NODE_COUNT] = {4U, 4U, 4U};
    const uint8_t errors[FAST_NODE_COUNT] = {0U, 0U, 0U};

    FAST_ASSERT(_fast_prepare(2U, false, lengths, data, errors), "suppressed callback fixture");
    _fast_test.suppress_second = true;
    FAST_ASSERT(_fast_start(0U), "suppressed request");
    FAST_ASSERT(!_fast_nodes[1].pending && !_fast_nodes[1].fast_active,
                "negative callback result releases the local chain immediately");
    FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], _fast_test.expected.bytes, 16U) == 0,
                "predecessor after suppressed callback");
    FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], UINT32_MAX) == 0,
                "suppressed callback has no pending timeout");
    FAST_ASSERT(_fast_test.node[1].sends == 0U && !_fast_nodes[1].fast_active,
                "no late send or retained chain");
    _fast_test.suppress_second = false;
    FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], _fast_test.request.bytes,
                _fast_test.request_len) == 0, "fresh request after suppression");
    FAST_ASSERT(_fast_nodes[1].pending && _fast_nodes[1].pending_us == 0U,
                "successor reply is already staged without extra RDT");
    FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], 1U) == 0 &&
                _fast_test.node[1].sends == 0U, "staged data still waits for predecessor");
    FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], _fast_test.expected.bytes, 16U) == 0,
                "fresh predecessor");
    FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], 0U) == 0 &&
                _fast_test.node[1].sends == 0U, "zero step remains inert");
    FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], 1U) == 0 &&
                _fast_test.node[1].sends == 1U && _fast_test.node[1].len == 8U &&
                memcmp(_fast_test.node[1].bytes, &_fast_test.expected.bytes[16], 8U) == 0,
                "automatic reply uses predecessor cumulative CRC");

    for (uint8_t disabled = 0U; disabled < 2U; ++disabled)
    {
        FAST_ASSERT(_fast_prepare(2U, false, lengths, data, errors), "disabled callback fixture");
        const struct dynamixel_config original = _fast_nodes[1].config;
        struct dynamixel_config config = original;
        if (disabled == 0U)
        {
            config.on_read = NULL;
        }
        else
        {
            config.on_send = NULL;
        }
        FAST_ASSERT(dynamixel_init(&_fast_nodes[1], &config) == 0, "disabled callback init");
        FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], _fast_test.request.bytes,
                    _fast_test.request_len) == 0, "request without a required operation hook");
        FAST_ASSERT(!_fast_nodes[1].fast_active && !_fast_nodes[1].pending &&
                    _fast_test.node[1].messages == (disabled == 0U ? 0U : 1U),
                    "disabled callback leaves no local chain or pending transmission");
        FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], _fast_test.expected.bytes,
                    _fast_test.expected_len) == 0, "drain unrelated aggregate");
        FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], UINT32_MAX) == 0 &&
                    _fast_test.node[1].sends == 0U, "disabled callback never sends");
        FAST_ASSERT(dynamixel_init(&_fast_nodes[1], &original) == 0, "restore callback config");
        FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], _fast_test.request.bytes,
                    _fast_test.request_len) == 0 && _fast_nodes[1].pending,
                    "normal request can stage a reply after restoration");
    }

    FAST_ASSERT(_fast_prepare(3U, false, lengths, data, errors), "baud zero fixture");
    for (uint8_t node = 0U; node < 3U; ++node)
    {
        struct dynamixel_config config = _fast_nodes[node].config;
        config.baud = DYNAMIXEL_BAUD_DISABLED;
        FAST_ASSERT(dynamixel_init(&_fast_nodes[node], &config) == 0, "baud zero init");
    }
    FAST_ASSERT(_fast_start(0U), "baud zero request");
    FAST_ASSERT(_fast_finish(1U), "baud zero preserves predecessor chain");

    FAST_ASSERT(_fast_prepare(2U, false, lengths, data, errors), "timeout zero fixture");
    {
        struct dynamixel_config config = _fast_nodes[1].config;
        config.timeout = 0U;
        FAST_ASSERT(dynamixel_init(&_fast_nodes[1], &config) == 0, "timeout zero init");
    }
    FAST_ASSERT(_fast_start(0U), "timeout zero request");
    FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], UINT32_MAX) == 0,
                "timeout zero disables Fast receive timeout");
    FAST_ASSERT(_fast_test.node[1].sends == 0U && _fast_nodes[1].fast_waiting,
                "chain remains pending while timeout is disabled");
    FAST_ASSERT(dynamixel_on_recv(&_fast_nodes[1], _fast_test.expected.bytes, 16U) == 0,
                "predecessor after timeout-disabled wait");
    FAST_ASSERT(dynamixel_on_step(&_fast_nodes[1], 1U) == 0 &&
                _fast_test.node[1].sends == 1U,
                "valid predecessor releases the waiting reply");
    return true;
}

bool test_fast(void)
{
    FAST_ASSERT(_fast_vectors(), "official vectors and fragmentation");
    FAST_ASSERT(_fast_payloads(), "raw payloads and streaming");
    FAST_ASSERT(_fast_failures(), "predecessor failure recovery");
    FAST_ASSERT(_fast_timing(), "callback suppression and lifetime boundaries");
    printf("  PASS: fast_read_chain (official vectors, streaming, errors, recovery)\n");
    return true;
}

#if defined(DYNAMIXEL_FAST_STANDALONE)
/// @brief 在不依赖共用 SIL 运行器的情况下运行 Fast Read 回归测试可执行文件。
/// @return 成功返回零；任一回归失败返回一。
int main(void)
{
    return test_fast() ? 0 : 1;
}
#endif
