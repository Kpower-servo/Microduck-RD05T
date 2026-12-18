/// @file  damiao.h
/// @brief DaMiao CAN 电机协议接口。
#ifndef _DAMIAO_H_
#define _DAMIAO_H_

#include "damiao_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化一个 DaMiao CAN 协议对象。
/// @param self [in,out] 调用方持有的协议对象；重新初始化时该实例上不得有正在执行的 API 调用或回调。
/// @param config [in] 调用方持有的配置，将被复制进对象；它不得指向 self 内部，且仅在本次调用期间需要保持有效。
/// @return 成功时返回 0；指针非法、电机 ID 超出 0..15 范围、CAN ID 非法或数值上下限非法时返回 `EINVAL`。
error_t damiao_init(damiao_t self, const struct damiao_config *config);

/// @brief 分配并初始化一个 DaMiao CAN 协议对象。
/// @param config [in] 调用方持有的配置，将被复制进对象。
/// @return 分配得到的对象指针；分配或初始化失败时返回 NULL。
damiao_t damiao_create(const struct damiao_config *config);

/// @brief 释放动态分配的 DaMiao CAN 协议对象。
/// @details 只有 `damiao_create` 返回的对象才允许被删除。调用方
///          必须确保此刻没有正在执行的回调，也没有并发的接收操作。
/// @param self [in,out] 所持有对象指针的地址；成功时被清空。
/// @return 成功时返回 0；参数或对象指针为 NULL 时返回 `EINVAL`。
error_t damiao_delete(damiao_t *self);

/// @brief 打包并发送一个 DaMiao 反馈帧。
/// @details 可在模块回调中针对同一个已初始化实例同步调用。
///          发送钩子必须在返回之前取走该帧，
///          因为它的存储空间仅在本次调用内有效。
/// @param self [in,out] 协议对象。
/// @param feedback [in] 调用方持有的反馈数据，仅在本次调用期间借用。
/// @return 成功时返回 0；必需的输入非法时返回 `EINVAL`；
///         未配置发送钩子时返回 `ENODEV`。
error_t damiao_echo(damiao_t self,
                    const struct damiao_feedback *feedback);

/// @brief 将一个收到的 CAN 帧送入 DaMiao 协议解析器。
/// @details 可在模块回调中针对同一个已初始化实例同步调用。
///          生命周期相关的调用必须等待所有
///          嵌套的接收调用返回。
/// @param self [in,out] 协议对象。
/// @param frame [in] 收到的 CAN 帧，仅在本次调用期间借用。
/// @return 已处理或被忽略时返回 0；必需的输入非法时返回 `EINVAL`。
error_t damiao_on_recv(damiao_t self, const struct damiao_frame *frame);

#ifdef __cplusplus
}
#endif

#endif /* _DAMIAO_H_ */
