/// @file  canopen_slave_305.h
/// @brief 经典 CANopen CiA-305 LSS 受控设备接口。
#ifndef _CANOPEN_SLAVE_305_H_
#define _CANOPEN_SLAVE_305_H_

#include "canopen_config.h"

#ifdef __cplusplus
extern "C"
{
#endif

#if CANOPEN_ENABLE_305

#include "canopen_define.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- 内部派发入口（由 CANopen 核心调用）---- */

/// @brief 为 LSS 从站处理一帧已接收的 CAN 帧。
/// @param self [in,out] 已初始化的 LSS 从站实例。
/// @param frame [in] 借用的帧，仅在本次调用期间有效。
/// @return 该帧作为 LSS 报文被消费时返回 true。
bool _canopen_lss_slave_recv(struct canopen_lss_slave *self,
                             const struct canopen_frame *frame);

/// @brief 构造一帧待发送的 LSS 响应帧。
/// @param self [in,out] 已初始化的 LSS 从站实例。
/// @param frame [out] 目标帧，填入 COB-ID 与负载。
/// @return 有待发送的响应时返回 true。
bool _canopen_lss_slave_send(struct canopen_lss_slave *self,
                             struct canopen_frame *frame);

/// @brief 推进 LSS 从站定时器与已调度的动作。
/// @param self [in,out] 已初始化的 LSS 从站实例。
/// @param elapsed_us [in] 自上次调用以来经过的微秒数。
void _canopen_lss_slave_poll(struct canopen_lss_slave *self,
                             uint32_t elapsed_us);

/* ---- 公开 API ---- */

/// @brief 初始化带硬件波特率回调的 LSS 受控设备。
/// @param self [out] 由调用方拥有的存储空间，在实例存活期间保持有效。
/// @param config [in] 独立配置，node-ID 为 1..127 或 255
///        （未配置），在初始化时被拷贝；不得与
///        self 重叠。回调目标在实例存活期间保持有效。
/// @return 成功返回 0，参数缺失或 node-ID 无效返回 EINVAL。
error_t canopen_lss_slave_init_config(
    struct canopen_lss_slave *self, const struct canopen_lss_slave_config *config);

/// @brief 初始化一个 LSS 受控设备实例。
/// @details 不带硬件波特率回调的兼容性入口。
///          激活时失败，baud_result == -ENOSYS。实际切换波特率请使用
///          init_config。重新初始化要求对象处于静止状态。
/// @param self [out] 由调用方拥有的存储空间，在实例存活期间保持有效。
/// @param node_id [in] 用于 Inquire LSS Address 响应的初始 node-ID。
/// @param vendor_id [in] LSS 地址中的 Vendor-ID 分量。
/// @param product_code [in] LSS 地址中的 Product-Code 分量。
/// @param revision_number [in] LSS 地址中的 Revision-Number 分量。
/// @param serial_number [in] LSS 地址中的 Serial-Number 分量。
/// @param on_store [in] 可选回调，在收到 Store Configuration 时被调用。
void canopen_lss_slave_init(struct canopen_lss_slave *self,
                            uint8_t node_id, uint32_t vendor_id,
                            uint32_t product_code, uint32_t revision_number,
                            uint32_t serial_number, void (*on_store)(void));

/// @brief 为 LSS 受控设备处理一帧已接收的 CAN 帧。
/// @param self [in,out] 已初始化的 LSS 从站实例。
/// @param frame [in] 借用的帧，仅在本次调用期间有效。
/// @return 该帧作为 LSS 报文被消费时返回 true。
bool canopen_lss_slave_recv(struct canopen_lss_slave *self,
                            struct canopen_frame *frame);

/// @brief 构造一帧待发送的 LSS 响应帧。
/// @param self [in,out] 已初始化的 LSS 从站实例。
/// @param frame [out] 目标帧，填入 COB-ID 与负载。
/// @return 有待发送的响应时返回 true。
bool canopen_lss_slave_send(struct canopen_lss_slave *self,
                            struct canopen_frame *frame);

/// @brief 推进 LSS 从站定时器，包括延迟执行的波特率激活。
/// @details 硬件回调在首次延时之后运行一次。切换成功
///          会重新开始一个完整的延时；此前多出的时间不会被复用。
///          请检查 baud_state/baud_result 判断完成或失败。激活失败
///          只能通过新的 Activate Bit Timing 命令重试。
/// @param self [in,out] 已初始化的 LSS 从站实例。
/// @param elapsed_us [in] 自上次调用以来经过的微秒数。传入零
///        不会推进任何正延时；配置为零延时则立即执行。
void canopen_lss_slave_poll(struct canopen_lss_slave *self,
                            uint32_t elapsed_us);

/// @brief 查询 identify 功能是否处于激活状态。
/// @param self [in] 已初始化的 LSS 从站实例。
/// @return identify 处于激活状态时返回 true。
bool canopen_lss_slave_identify_get(const struct canopen_lss_slave *self);

#endif /* CANOPEN_ENABLE_305 */

#ifdef __cplusplus
}
#endif

#endif /* _CANOPEN_SLAVE_305_H_ */
