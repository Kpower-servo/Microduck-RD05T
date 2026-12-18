/// @file sdk_bridge.c
/// @brief 供官方 SDK 使用的三设备控制表与字节流夹具。

#include "dynamixel.h"
#include "base.h"
#include <stddef.h>
#include <string.h>

#if defined(_WIN32)
#define SDK_EXPORT __declspec(dllexport)
#else
#define SDK_EXPORT
#endif

#define SDK_NODES 3U
#define SDK_TABLE_SIZE 512U
#define SDK_QUEUE_SIZE 8192U

static const uint8_t _sdk_ids[SDK_NODES] = {3U, 7U, 4U};
static struct dynamixel _sdk_nodes[SDK_NODES];
static uint8_t _sdk_table[SDK_NODES][SDK_TABLE_SIZE];
static uint8_t _sdk_error[SDK_NODES];
static uint8_t _sdk_wire[SDK_QUEUE_SIZE];
static uint32_t _sdk_wire_len;
static uint8_t _sdk_event[SDK_QUEUE_SIZE];
static uint32_t _sdk_event_len;
static uint8_t _sdk_active;
static uint8_t _sdk_sender;
static uint32_t _sdk_fault;
static uint32_t _sdk_writes;
static uint32_t _sdk_time;
static uint32_t _sdk_chunk;
static uint32_t _sdk_sent;

/// @brief 暂存一次线上发送，直到当前的组件回调返回。
/// @param data [in] 回调期间借用的线片段。
/// @param len [in] 片段大小，单位字节。
static void _sdk_send(const void *data, uint32_t len)
{
    if ((_sdk_event_len != 0U) || (len > sizeof(_sdk_event)))
    {
        _sdk_fault = 1U;
        return;
    }
    (void)memcpy(_sdk_event, data, len);
    _sdk_event_len = len;
    _sdk_sender = _sdk_active;
    _sdk_sent++;
}

/// @brief 为每种读变体填充归一化的控制表字节。
/// @param self [in,out] 发起调用的夹具实例，无 API 重入。
/// @param request [in] 不可变的描述符，带有可写输出存储，仅在本次回调期间有效。
/// @return 原始协议状态字节。
static error_t _sdk_read(dynamixel_t self, const struct dynamixel_read *request)
{
    const size_t node = (size_t)(self - _sdk_nodes);
    if ((uint32_t)request->addr + request->length > SDK_TABLE_SIZE)
    {
        return DYNAMIXEL_ERROR_DATA_RANGE;
    }
    (void)memcpy(request->data, &_sdk_table[node][request->addr], request->length);
    return _sdk_error[node];
}

/// @brief 执行归一化的立即写，并拒绝不支持的 Reg Write。
/// @param self [in,out] 发起调用的夹具实例，无 API 重入。
/// @param request [in] 已校验的写请求，在本次回调期间借用。
/// @return 原始协议状态字节。
static error_t _sdk_write(dynamixel_t self, const struct dynamixel_write *request)
{
    const size_t node = (size_t)(self - _sdk_nodes);
    if ((request == NULL) || request->reg ||
        ((uint32_t)request->addr + request->length > SDK_TABLE_SIZE))
    {
        return DYNAMIXEL_ERROR_DATA_RANGE;
    }
    (void)memcpy(&_sdk_table[node][request->addr], request->data, request->length);
    _sdk_writes++;
    return DYNAMIXEL_ERROR_NONE;
}

/// @brief 在回调返回之后路由一次已完成的物理发送。
static void _sdk_route(void)
{
    if (_sdk_event_len == 0U)
    {
        return;
    }
    if (_sdk_event_len + _sdk_wire_len > sizeof(_sdk_wire))
    {
        _sdk_fault = 3U;
        _sdk_event_len = 0U;
        return;
    }
    (void)memcpy(&_sdk_wire[_sdk_wire_len], _sdk_event, _sdk_event_len);
    _sdk_wire_len += _sdk_event_len;
    for (uint8_t node = 0U; node < SDK_NODES; ++node)
    {
        if (node == _sdk_sender)
        {
            continue;
        }
        for (uint32_t offset = 0U; offset < _sdk_event_len;)
        {
            const uint32_t remaining = _sdk_event_len - offset;
            const uint32_t take = (remaining < _sdk_chunk) ? remaining : _sdk_chunk;
            (void)dynamixel_on_recv(&_sdk_nodes[node], &_sdk_event[offset], take);
            offset += take;
        }
    }
    _sdk_event_len = 0U;
}

/// @brief 初始化三个真实的组件实例和测试用控制表。
/// @param chunk [in] 每个模拟接收 UART/DMA 片段的最大尺寸。
/// @return 成功返回零，否则返回组件初始化错误。
SDK_EXPORT int sdk_bus_init(uint32_t chunk)
{
    _sdk_wire_len = 0U;
    _sdk_event_len = 0U;
    _sdk_fault = 0U;
    _sdk_writes = 0U;
    _sdk_time = 0U;
    _sdk_sent = 0U;
    _sdk_chunk = (chunk == 0U) ? 1U : chunk;
    (void)memset(_sdk_error, 0, sizeof(_sdk_error));
    (void)memset(_sdk_table, 0, sizeof(_sdk_table));
    for (uint8_t node = 0U; node < SDK_NODES; ++node)
    {
        const struct dynamixel_config config = {
            .id = _sdk_ids[node], .model_number = 0x04B0U,
            .firmware_version = 0x34U, .timeout = 2000U,
            .baud = DYNAMIXEL_BAUD_1000000, .return_delay_us = 1U,
            .on_send = _sdk_send, .on_read = _sdk_read, .on_write = _sdk_write
        };
        const error_t result = dynamixel_init(&_sdk_nodes[node], &config);
        if (result != 0)
        {
            return result;
        }
    }
    return 0;
}

/// @brief 把 SDK 实际产生的请求字节送入全部三个从机。
/// @param data [in] 本次调用期间借用的请求字节。
/// @param len [in] 请求字节数。
/// @return 被接受的字节数。
SDK_EXPORT uint32_t sdk_bus_write(const uint8_t *data, uint32_t len)
{
    for (uint8_t node = 0U; node < SDK_NODES; ++node)
    {
        _sdk_active = node;
        for (uint32_t offset = 0U; offset < len;)
        {
            const uint32_t remaining = len - offset;
            const uint32_t take = (remaining < _sdk_chunk) ? remaining : _sdk_chunk;
            (void)dynamixel_on_recv(&_sdk_nodes[node], &data[offset], take);
            offset += take;
            _sdk_route();
        }
    }
    return len;
}

/// @brief 推进所有从机，并收集它们实际发出的线上数据。
/// @param elapsed [in] 模拟流逝的微秒数。
SDK_EXPORT void sdk_bus_step(uint32_t elapsed)
{
    _sdk_time += elapsed;
    for (uint8_t node = 0U; node < SDK_NODES; ++node)
    {
        _sdk_active = node;
        (void)dynamixel_on_step(&_sdk_nodes[node], elapsed);
        _sdk_route();
    }
}

/// @brief 读取可用的物理字节，不解释任何协议字段。
/// @param data [out] 由调用方持有的输出缓冲区，有效长度为 len 字节。
/// @param len [in] 最多读取的字节数。
/// @return 实际读取的字节数。
SDK_EXPORT uint32_t sdk_bus_read(uint8_t *data, uint32_t len)
{
    const uint32_t take = (len < _sdk_wire_len) ? len : _sdk_wire_len;
    (void)memcpy(data, _sdk_wire, take);
    _sdk_wire_len -= take;
    (void)memmove(_sdk_wire, &_sdk_wire[take], _sdk_wire_len);
    return take;
}

/// @brief 清空已排队的控制器 RX 字节，但不重置从机状态。
SDK_EXPORT void sdk_bus_clear(void)
{
    _sdk_wire_len = 0U;
}

/// @brief 查询用于校验完整操作的夹具计数器。
/// @param field [in] 零表示可用字节数；一表示时间；二表示错误；三表示写次数；四表示发送次数。
/// @return 所选的无符号计数器；字段未知时返回 UINT32_MAX。
SDK_EXPORT uint32_t sdk_bus_counter(uint32_t field)
{
    switch (field)
    {
    case 0U: return _sdk_wire_len;
    case 1U: return _sdk_time;
    case 2U: return _sdk_fault;
    case 3U: return _sdk_writes;
    case 4U: return _sdk_sent;
    default: return UINT32_MAX;
    }
}

/// @brief 修改一个模拟控制表字节或原始设备错误值。
/// @param id [in] 设备 ID，取三、七或四。
/// @param address [in] 表内地址；取 SDK_TABLE_SIZE 则设置设备错误。
/// @param value [in] 新的无符号字节值。
/// @return 成功返回零；设备/地址非法返回负一。
SDK_EXPORT int sdk_bus_set(uint8_t id, uint16_t address, uint8_t value)
{
    for (uint8_t node = 0U; node < SDK_NODES; ++node)
    {
        if (_sdk_ids[node] != id)
        {
            continue;
        }
        if (address < SDK_TABLE_SIZE)
        {
            _sdk_table[node][address] = value;
            return 0;
        }
        if (address == SDK_TABLE_SIZE)
        {
            _sdk_error[node] = value;
            return 0;
        }
    }
    return -1;
}

/// @brief 读取一个模拟控制表字节，用于校验写入结果。
/// @param id [in] 设备 ID，取三、七或四。
/// @param address [in] 表内字节地址。
/// @return 字节值；设备/地址非法时返回负一。
SDK_EXPORT int sdk_bus_get(uint8_t id, uint16_t address)
{
    for (uint8_t node = 0U; node < SDK_NODES; ++node)
    {
        if ((_sdk_ids[node] == id) && (address < SDK_TABLE_SIZE))
        {
            return _sdk_table[node][address];
        }
    }
    return -1;
}
