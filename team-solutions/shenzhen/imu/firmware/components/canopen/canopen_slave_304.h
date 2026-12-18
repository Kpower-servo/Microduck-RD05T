/// @file  canopen_slave_304.h
/// @brief 经典 CANopen CiA-304 安全通信（SRDO）接口。
#ifndef _CANOPEN_SLAVE_304_H_
#define _CANOPEN_SLAVE_304_H_

#include "canopen_config.h"

#ifdef __cplusplus
extern "C"
{
#endif

#if CANOPEN_ENABLE_304

#include "canopen_define.h"

#include <stdbool.h>

/* ---- 内部派发入口（由 CANopen 核心调用）---- */

/// @brief 消费一帧受支持的安全对编解码数据。
/// @param self [in,out] 已初始化的安全实例；调用必须串行化。
/// @param frame [in] 同步借用的 CAN 帧；回调不得重入。
/// @return 该帧属于已启用的接收对时返回 true。
bool _canopen_safety_recv(struct canopen_safety *self,
                          const struct canopen_frame *frame);
/// @brief 产生当前发送对中下一帧待发数据。
/// @param self [in,out] 已初始化的安全实例；调用必须串行化。
/// @param frame [out] 由调用方拥有的帧；没有待发帧时保持不变。
void _canopen_safety_send(struct canopen_safety *self,
                          struct canopen_frame *frame);
/// @brief 为所属的 CANopen 核心推进安全定时器。
/// @param self [in,out] 已初始化的安全实例；调用必须串行化。
/// @param elapsed_us [in] 经过的微秒数；0 表示所有状态保持不变。
void _canopen_safety_poll(struct canopen_safety *self,
                          uint32_t elapsed_us);

/* ---- 公开 API ---- */

/// @brief 初始化一个安全通信实例。
/// @param self [out] 由调用方拥有的存储空间，在实例存活期间保持有效。
/// @param config [in] 同步消费的独立配置。负载长度
/// 必须为 0..5；长度无效时实例保持未初始化状态。
void canopen_safety_init(struct canopen_safety *self,
                         const struct canopen_safety_config *config);

/// @brief 推进安全定时器，包括发送调度与接收超时。
/// @param self [in,out] 已初始化的安全实例。
/// @param elapsed_us [in] 自上次调用以来经过的微秒数；0 表示无动作。
void canopen_safety_poll(struct canopen_safety *self, uint32_t elapsed_us);

/// @brief 设置下一个发送周期要传输的 SRDO 数据。
/// @param self [in,out] 已初始化的安全实例。
/// @param data [in] 本次调用期间借用的数据缓冲区，1..5 字节。
/// @param len [in] 拷贝的字节数（1..5）；长度无效时被忽略。
void canopen_safety_data_set(struct canopen_safety *self,
                             const uint8_t *data, uint8_t len);

/// @brief 激活 STO（安全转矩关闭）。
/// @param self [in,out] 已初始化的安全实例。
void canopen_safety_sto_activate(struct canopen_safety *self);

/// @brief 解除 STO（安全转矩关闭）。
/// @param self [in,out] 已初始化的安全实例。
void canopen_safety_sto_deactivate(struct canopen_safety *self);

/// @brief 查询当前安全状态。
/// @param self [in] 已初始化的安全实例。
/// @return STO 处于激活状态（安全状态）时返回 true。
bool canopen_safety_state_get(const struct canopen_safety *self);

#endif /* CANOPEN_ENABLE_304 */

#ifdef __cplusplus
}
#endif

#endif /* _CANOPEN_SLAVE_304_H_ */
