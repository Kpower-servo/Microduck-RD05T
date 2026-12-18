/// @file benchmark.c
/// @brief 面向 DYNAMIXEL 解析器、应答与 Fast 链的主机参考性基准测试。
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "base.h"
#include "dynamixel.h"

#ifndef DYNAMIXEL_BENCH_ITERATIONS
#define DYNAMIXEL_BENCH_ITERATIONS 2000000U
#endif

#define BENCH_CAPACITY 2048U
#define BENCH_CHECK(condition, text) do { if (!(condition)) { \
    printf("FAIL: %s (%s:%d)\n", (text), __func__, __LINE__); return false; \
} } while (0)

#pragma pack(push, 1)
union benchmark_packet
{
    uint8_t bytes[BENCH_CAPACITY];
    struct
    {
        uint8_t header[4];
        uint8_t id;
        uint16_t length;
        uint8_t instruction;
        uint8_t parameters[BENCH_CAPACITY - 8U];
    };
};
union benchmark_word
{
    uint8_t bytes[2];
    uint16_t value;
};
#pragma pack(pop)

_Static_assert(sizeof(union benchmark_packet) == BENCH_CAPACITY, "packet capacity");
_Static_assert(offsetof(union benchmark_packet, length) == 5U, "length offset");
_Static_assert(offsetof(union benchmark_packet, parameters) == 8U, "parameters offset");
_Static_assert(sizeof(union benchmark_word) == 2U, "CRC size");
_Static_assert(DYNAMIXEL_BUFFER_SIZE >= 256U, "benchmark requires buffer >=256");

static struct dynamixel _nodes[3];
static union benchmark_packet _request_packet;
static uint8_t _batch[BENCH_CAPACITY];
static uint8_t _transmitted[DYNAMIXEL_BUFFER_SIZE];
static uint8_t _payload[240U];
static uint32_t _transmitted_length;
static uint32_t _messages;
static uint32_t _sends;
static uint32_t _checksum;
static error_t _api_errors;
static bool _capture;
static bool _read_reply;

/// @brief 在基准测试前用独立的逐位方式计算 Protocol 2.0 CRC。
/// @param bytes [in] 借用的输入字节。
/// @param length [in] 输入字节数。
/// @return 多项式为 0x8005、初始状态为零的 CRC16。
static uint16_t _crc(const uint8_t *bytes, uint32_t length)
{
    uint16_t crc = 0U;
    for (uint32_t i = 0U; i < length; ++i)
    {
        crc ^= (uint16_t)((uint16_t)bytes[i] << 8U);
        for (uint8_t bit = 0U; bit < 8U; ++bit)
        {
            crc = (crc & 0x8000U) != 0U
                ? (uint16_t)((crc << 1U) ^ 0x8005U)
                : (uint16_t)(crc << 1U);
        }
    }
    return crc;
}

/// @brief 在计时循环之外构造一个规范的请求。
/// @param id [in] 目标包 ID。
/// @param instruction [in] 原始指令字节。
/// @param params [in] 借用的参数；length 为零时为 NULL。
/// @param length [in] 参数长度，单位字节。
/// @return 共用请求包中完整的填充后线长度。
static uint32_t _build(uint8_t id, uint8_t instruction, const uint8_t *params,
                       uint32_t length)
{
    uint32_t out = 8U;
    uint8_t previous2 = 0U;
    uint8_t previous1 = instruction;
    union benchmark_word tail = {.value = 0U};
    _request_packet.header[0] = 0xFFU;
    _request_packet.header[1] = 0xFFU;
    _request_packet.header[2] = 0xFDU;
    _request_packet.header[3] = 0U;
    _request_packet.id = id;
    _request_packet.instruction = instruction;
    for (uint32_t i = 0U; i < length; ++i)
    {
        const uint8_t value = params[i];
        _request_packet.bytes[out++] = value;
        if ((i >= 1U) && (previous2 == 0xFFU) &&
            (previous1 == 0xFFU) && (value == 0xFDU))
        {
            _request_packet.bytes[out++] = 0xFDU;
        }
        previous2 = previous1;
        previous1 = value;
    }
    _request_packet.length = CPU_TO_LE16((uint16_t)(out - 5U));
    tail.value = CPU_TO_LE16(_crc(_request_packet.bytes, out));
    (void)memcpy(&_request_packet.bytes[out], tail.bytes, sizeof(tail));
    return out + 2U;
}

/// @brief 填充所请求的字节，并计入归一化的读操作。
/// @param self [in,out] 发起调用的节点，无 API 重入。
/// @param request [in] 不可变的描述符，带有可写输出存储，仅在本次回调期间有效。
/// @return 返回零以作出应答；仅做解析器的基准测试则返回负的 EINVAL。
static error_t _read(dynamixel_t self, const struct dynamixel_read *request)
{
    _messages++;
    _checksum += request->addr + request->length + self->member_index;
    if (!_read_reply)
    {
        return -EINVAL;
    }
    (void)memcpy(request->data, _payload, request->length);
    return 0;
}

/// @brief 在解析器基准测试中消费归一化的写请求，不作应答。
/// @param self [in,out] 发起调用的节点，无 API 重入。
/// @param request [in] 已校验的写请求，在本次回调期间借用。
/// @return 返回负的 EINVAL 以抑制应答。
static error_t _write(dynamixel_t self, const struct dynamixel_write *request)
{
    const uint8_t *bytes = request->data;
    _messages++;
    _checksum += request->addr + request->length + self->member_index + bytes[0];
    return -EINVAL;
}

/// @brief 在不计传输开销的前提下计入输出，仅捕获 Fast 分段。
/// @param data [in] 回调期间借用的待发送字节。
/// @param length [in] 待发送的线长度，单位字节。
static void _send(const void *data, uint32_t length)
{
    const uint8_t *bytes = data;
    _sends++;
    _checksum += length + bytes[length - 1U];
    if (_capture)
    {
        _transmitted_length = length;
        (void)memcpy(_transmitted, data, length);
    }
}

/// @brief 在计时区间之外建立一个独立的基准测试实例。
/// @param index [in] 节点存储下标，从零到二。
/// @param id [in] 本地 Protocol 2.0 ID。
/// @return 组件初始化成功返回 true。
static bool _setup(uint32_t index, uint8_t id)
{
    const struct dynamixel_config config = {
        .id = id, .model_number = 0x1234U, .firmware_version = 1U,
        .timeout = 1500U, .baud = DYNAMIXEL_BAUD_1000000, .return_delay_us = 1U,
        .on_send = _send, .on_read = _read, .on_write = _write
    };
    _capture = false;
    _read_reply = false;
    BENCH_CHECK(index < 3U, "valid fixture index");
    BENCH_CHECK(dynamixel_init(&_nodes[index], &config) == 0, "initialize fixture");
    return true;
}

/// @brief 在计时循环之后打印每次操作的墙钟耗时和校验和。
/// @param name [in] 静态的基准测试标签。
/// @param begin [in] 起始时间戳，UTC。
/// @param end [in] 结束时间戳，UTC。
/// @param operations [in] 完整协议操作的数量。
static void _report(const char *name, const struct timespec *begin,
                    const struct timespec *end, uint32_t operations)
{
    const double seconds = (double)(end->tv_sec - begin->tv_sec) +
        (double)(end->tv_nsec - begin->tv_nsec) / 1000000000.0;
    const double nanoseconds = seconds * 1000000000.0 / (double)operations;
    printf("%-24s %10.1f ns/op  %7.3f s  checksum=%u\n",
           name, nanoseconds, seconds, (unsigned)_checksum);
    (void)fflush(stdout);
}

/// @brief 测量对单个重复请求或拼接请求批次的接收派发开销。
/// @param name [in] 基准测试标签。
/// @param id [in] 请求目的地址。
/// @param instruction [in] 原始指令字节。
/// @param params [in] 借用的请求参数；length 为零时为 NULL。
/// @param length [in] 参数长度，单位字节。
/// @param batch [in] 每次接收调用的副本数。
/// @param delivered [in] 每个请求是否都应到达应用。
/// @return 计时操作保持预期的回调与 API 结果时返回 true。
static bool _receive(const char *name, uint8_t id, uint8_t instruction,
                     const uint8_t *params, uint32_t length, uint32_t batch,
                     bool delivered)
{
    struct timespec begin = {0};
    struct timespec end = {0};
    const uint32_t wire_length = _build(id, instruction, params, length);
    const uint32_t iterations = DYNAMIXEL_BENCH_ITERATIONS / batch;
    const uint32_t old_messages = _messages;
    BENCH_CHECK(_setup(0U, 1U), "setup receive benchmark");
    BENCH_CHECK(wire_length * batch <= sizeof(_batch), "batch capacity");
    for (uint32_t i = 0U; i < batch; ++i)
    {
        (void)memcpy(&_batch[i * wire_length], _request_packet.bytes, wire_length);
    }
    BENCH_CHECK(timespec_get(&begin, TIME_UTC) == TIME_UTC, "start clock");
    for (uint32_t i = 0U; i < iterations; ++i)
    {
        _api_errors |= dynamixel_on_recv(&_nodes[0], _batch, wire_length * batch);
    }
    BENCH_CHECK(timespec_get(&end, TIME_UTC) == TIME_UTC, "end clock");
    BENCH_CHECK(_messages - old_messages == (delivered ? iterations * batch : 0U),
                "receive callback count");
    BENCH_CHECK(_api_errors == 0, "receive API results");
    _report(name, &begin, &end, iterations * batch);
    return true;
}

/// @brief 用常量数据或含填充的数据测量请求、应答编码与延迟发送。
/// @param stuffed [in] 应答是否重复 FF FF FD 序列。
/// @return 每个被测周期恰好产生一次应答时返回 true。
static bool _read_cycle(bool stuffed)
{
    struct timespec begin = {0};
    struct timespec end = {0};
    const uint32_t old_sends = _sends;
    const uint16_t length = stuffed ? 180U : 240U;
    const uint16_t parameters[2] = {CPU_TO_LE16(0U), CPU_TO_LE16(length)};
    const uint32_t wire_length = _build(1U, DYNAMIXEL_INST_READ,
        (const uint8_t *)(const void *)parameters, sizeof(parameters));
    BENCH_CHECK(_setup(0U, 1U), "setup read reply benchmark");
    _read_reply = true;
    for (uint32_t i = 0U; i < sizeof(_payload); ++i)
    {
        _payload[i] = stuffed ? (i % 3U == 2U ? 0xFDU : 0xFFU) : 0xAAU;
    }
    BENCH_CHECK(timespec_get(&begin, TIME_UTC) == TIME_UTC, "start read_reply clock");
    for (uint32_t i = 0U; i < DYNAMIXEL_BENCH_ITERATIONS; ++i)
    {
        _api_errors |= dynamixel_on_recv(&_nodes[0], _request_packet.bytes, wire_length);
        _api_errors |= dynamixel_on_step(&_nodes[0], 1U);
    }
    BENCH_CHECK(timespec_get(&end, TIME_UTC) == TIME_UTC, "end read_reply clock");
    BENCH_CHECK(_sends - old_sends == DYNAMIXEL_BENCH_ITERATIONS, "read_reply count");
    BENCH_CHECK(_api_errors == 0, "read_reply API results");
    _report(stuffed ? "read_reply180_stuffed_cycle" : "read_reply240_plain_cycle",
            &begin, &end, DYNAMIXEL_BENCH_ITERATIONS);
    return true;
}

/// @brief 测量完整的三设备 Fast Sync Read 链，并校验累计 CRC。
/// @return 所有成员每个请求都恰好发出一个分片时返回 true。
static bool _fast(void)
{
    static const uint8_t params[] = {0x80U, 0U, 4U, 0U, 1U, 2U, 3U};
    struct timespec begin = {0};
    struct timespec end = {0};
    const uint32_t iterations = DYNAMIXEL_BENCH_ITERATIONS;
    const uint32_t old_sends = _sends;
    const uint32_t wire_length = _build(0xFEU, 0x8AU, params, sizeof(params));
    for (uint32_t i = 0U; i < 3U; ++i)
    {
        BENCH_CHECK(_setup(i, (uint8_t)(i + 1U)), "setup Fast member");
    }
    (void)memset(_payload, 0x42, sizeof(_payload));
    _capture = true;
    _read_reply = true;
    BENCH_CHECK(timespec_get(&begin, TIME_UTC) == TIME_UTC, "start Fast clock");
    for (uint32_t i = 0U; i < iterations; ++i)
    {
        for (uint32_t node = 0U; node < 3U; ++node)
        {
            _api_errors |= dynamixel_on_recv(&_nodes[node], _request_packet.bytes, wire_length);
        }
        _api_errors |= dynamixel_on_step(&_nodes[0], 1U);
        _api_errors |= dynamixel_on_recv(&_nodes[1], _transmitted, _transmitted_length);
        _api_errors |= dynamixel_on_recv(&_nodes[2], _transmitted, _transmitted_length);
        _api_errors |= dynamixel_on_step(&_nodes[1], 1U);
        _api_errors |= dynamixel_on_recv(&_nodes[0], _transmitted, _transmitted_length);
        _api_errors |= dynamixel_on_recv(&_nodes[2], _transmitted, _transmitted_length);
        _api_errors |= dynamixel_on_step(&_nodes[2], 1U);
        _api_errors |= dynamixel_on_recv(&_nodes[0], _transmitted, _transmitted_length);
        _api_errors |= dynamixel_on_recv(&_nodes[1], _transmitted, _transmitted_length);
    }
    BENCH_CHECK(timespec_get(&end, TIME_UTC) == TIME_UTC, "end Fast clock");
    if (_sends - old_sends != iterations * 3U)
    {
        printf("Fast diagnostic: sends=%u expected=%u errors=%d states=%u/%u/%u pending=%u/%u/%u\n",
               (unsigned)(_sends - old_sends), (unsigned)(iterations * 3U), _api_errors,
               (unsigned)_nodes[0].fast_waiting, (unsigned)_nodes[1].fast_waiting,
               (unsigned)_nodes[2].fast_waiting, (unsigned)_nodes[0].pending,
               (unsigned)_nodes[1].pending, (unsigned)_nodes[2].pending);
    }
    BENCH_CHECK(_sends - old_sends == iterations * 3U, "complete Fast chain count");
    BENCH_CHECK(_api_errors == 0, "Fast API results");
    _report("fast_sync_chain_3", &begin, &end, iterations);
    return true;
}

/// @brief 运行固定工作量的基准测试，各计时区间之外再做校验。
/// @return 基准测试夹具有效返回零，否则返回一。
int main(void)
{
    static const uint8_t read[] = {0x80U, 0U, 4U, 0U};
    static const uint8_t sync_read[] = {0x80U, 0U, 4U, 0U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 1U};
    uint8_t bulk_read[40];
    uint8_t sync_write[44] = {0x80U, 0U, 4U, 0U};
    uint8_t bulk_write[72];
    printf("DYNAMIXEL informational benchmark: iterations=%u buffer=%u\n",
           (unsigned)DYNAMIXEL_BENCH_ITERATIONS, (unsigned)DYNAMIXEL_BUFFER_SIZE);
    for (uint32_t i = 0U; i < 8U; ++i)
    {
        uint8_t id = i == 7U ? 1U : (uint8_t)(i + 2U);
        bulk_read[i * 5U] = id;
        bulk_read[i * 5U + 1U] = 0x80U;
        bulk_read[i * 5U + 2U] = 0U;
        bulk_read[i * 5U + 3U] = 4U;
        bulk_read[i * 5U + 4U] = 0U;
        sync_write[i * 5U + 4U] = id;
        (void)memset(&sync_write[i * 5U + 5U], 0xAA, 4U);
        (void)memcpy(&bulk_write[i * 9U], &bulk_read[i * 5U], 5U);
        (void)memset(&bulk_write[i * 9U + 5U], 0xAA, 4U);
    }
    if (!_receive("read_unicast", 1U, 0x02U, read, sizeof(read), 1U, true) ||
        !_receive("read_foreign", 7U, 0x02U, read, sizeof(read), 1U, false) ||
        !_receive("read_concat8", 1U, 0x02U, read, sizeof(read), 8U, true) ||
        !_receive("sync_read_8", 0xFEU, 0x82U, sync_read, sizeof(sync_read), 1U, true) ||
        !_receive("bulk_read_8", 0xFEU, 0x92U, bulk_read, sizeof(bulk_read), 1U, true) ||
        !_receive("sync_write_8", 0xFEU, 0x83U, sync_write, sizeof(sync_write), 1U, true) ||
        !_receive("bulk_write_8", 0xFEU, 0x93U, bulk_write, sizeof(bulk_write), 1U, true) ||
        !_read_cycle(false) || !_read_cycle(true) || !_fast())
    {
        return 1;
    }
    printf("checksum=%u messages=%u sends=%u api_errors=%d\n", (unsigned)_checksum,
           (unsigned)_messages, (unsigned)_sends, _api_errors);
    return 0;
}
