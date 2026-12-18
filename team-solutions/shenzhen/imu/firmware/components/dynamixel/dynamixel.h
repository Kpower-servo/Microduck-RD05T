/// @file  dynamixel.h
/// @brief DYNAMIXEL Protocol 2.0 从机接口。
///
/// 最小集成方式：一个由调用方持有的实例、一份配置，以及每个调度周期
/// 两次调用。先推进时间再送入字节，这样延迟应答与接收超时使用的是
/// 同一段流逝时间。
/// @code
/// static struct dynamixel bus;
///
/// void app_init(void)
/// {
///     const struct dynamixel_config config = {
///         .id = 1U, .model_number = 1200U, .firmware_version = 1U,
///         .timeout = 3000U, .baud = DYNAMIXEL_BAUD_57600,
///         .return_delay_us = 500U,
///         .on_send = uart_write,   // void(const void *data, uint32_t len)
///         .on_read = on_read,      // error_t(dynamixel_t, const struct dynamixel_read *)
///         .on_write = on_write    // error_t(dynamixel_t, const struct dynamixel_write *)
///     };
///     (void)dynamixel_init(&bus, &config);
/// }
///
/// void app_poll(const uint8_t *rx, uint32_t len, uint32_t elapsed_us)
/// {
///     (void)dynamixel_on_step(&bus, elapsed_us);
///     (void)dynamixel_on_recv(&bus, rx, len);
/// }
/// @endcode
/// 回调在 `dynamixel_on_recv` 内部同步执行；不要回调进入同一个实例，
/// 也不要持有其缓冲区。所有总线流量都必须送入，包括其他设备的应答，
/// 这样组调度才能继续推进。
#ifndef _DYNAMIXEL_H_
#define _DYNAMIXEL_H_

#include "dynamixel_define.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化一个 DYNAMIXEL 从机协议对象。
/// @param self [in,out] 由调用方持有的协议对象。
/// @param config [in] 由调用方持有的配置，会被拷贝进对象；它不得指向 self 内部，且仅在本次调用中需要。`id` 必须落在 0..`DYNAMIXEL_ID_MAX` 范围内。
/// @return 成功返回 0，强制输入非法时返回 `EINVAL`。
error_t dynamixel_init(dynamixel_t self, const struct dynamixel_config *config);

/// @brief 分配并初始化一个 DYNAMIXEL 从机协议对象。
/// @param config [in] 由调用方持有的配置，会被拷贝进对象。
/// @return 分配到的对象指针；分配或初始化失败时返回 NULL。
dynamixel_t dynamixel_create(const struct dynamixel_config *config);

/// @brief 释放动态分配的 DYNAMIXEL 从机协议对象。
/// @details 只有由 `dynamixel_create` 返回的对象才可以被删除。调用方必须确保
///          此时没有任何回调或并发的协议操作处于活动状态。
/// @param self [in,out] 所持有对象指针的地址；成功后被清空。
/// @return 成功返回 0，参数或对象指针为 NULL 时返回 `EINVAL`。
error_t dynamixel_delete(dynamixel_t *self);

/// @brief 将接收到的字节送入 DYNAMIXEL 分包解析器。
/// @param self [in,out] 协议对象。
/// @param data [in] 接收到的字节；仅当 len 为 0 时才允许为 NULL。
/// @param len [in] 接收到的字节数。
/// @note 读/写/控制回调在完整校验之后同步执行；其结果会在返回前完成编码与调度。
///       不得持有回调传入的缓冲区。
///       禁止在任何回调中调用同一实例的 API。
///       必须按总线上的先后顺序送入全部总线流量，包括其他设备的应答。
///       对于在周期末尾接收到的字节，应先推进流逝时间再送入。
/// @return 成功返回 0，输入非法时返回 `EINVAL`。
error_t dynamixel_on_recv(dynamixel_t self, const uint8_t *data, uint32_t len);

/// @brief 推进接收超时以及任何延迟应答的调度。
/// @param self [in,out] 协议对象。
/// @param elapsed_us [in] 距离上一次调用 `dynamixel_on_step()` 以来流逝的微秒数。
/// @return 成功返回 0，对象非法时返回 `EINVAL`。
/// @note 延迟应答会在本次调用中发出，因此 `on_send` 可能在推进该对象的
///       上下文中被触发。流逝时间为零时不做任何事情。
///       仅当 `config.baud` 不为 `DYNAMIXEL_BAUD_DISABLED` 时，广播 Ping
///       才使用与波特率相关的时隙。
///       Sync/Bulk 与 Fast 应答遵循请求列表顺序，每个后继在前驱被接收
///       或校验完成后才会被放行。
///       残缺的 Ping 相关帧会扣住其应答，直到帧完整或达到配置的接收
///       超时；不使用独立的总线空闲定时器。
error_t dynamixel_on_step(dynamixel_t self, uint32_t elapsed_us);

/// @brief 返回某波特率选择对应的总线速率（比特每秒）。
/// @param baud [in] 波特率选择；必须是受支持的速率之一。
/// @return 总线速率（比特每秒）；`DYNAMIXEL_BAUD_DISABLED` 时返回 0。
/// @details 用它来配置物理 UART。
uint32_t dynamixel_baud_rate(dynamixel_baud_t baud);

#ifdef __cplusplus
}
#endif

#endif /* _DYNAMIXEL_H_ */
