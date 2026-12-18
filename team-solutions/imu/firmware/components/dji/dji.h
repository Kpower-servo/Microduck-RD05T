/// @file  dji.h
/// @brief DJI 串行协议接口。
#ifndef _DJI_H_
#define _DJI_H_

#include "dji_define.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化一个 DJI 协议对象。
/// @param self [in,out] 调用方持有的协议对象。
/// @param config [in] 调用方持有的配置，将被复制进对象；它不得指向 self 内部，且仅在本次调用期间需要保持有效。
/// @return 成功时返回 0；必需的输入非法时返回 `EINVAL`。
error_t dji_init(dji_t self, const struct dji_config *config);

/// @brief 分配并初始化一个 DJI 协议对象。
/// @param config [in] 调用方持有的配置，将被复制进对象。
/// @return 分配得到的对象指针；分配或初始化失败时返回 NULL。
dji_t dji_create(const struct dji_config *config);

/// @brief 释放动态分配的 DJI 协议对象。
/// @details 只有 `dji_create` 返回的对象才允许被删除。调用方
///          必须确保此刻没有正在执行的回调，也没有并发的协议操作。
/// @param self [in,out] 所持有对象指针的地址；成功时被清空。
/// @return 成功时返回 0；参数或对象指针为 NULL 时返回 `EINVAL`。
error_t dji_delete(dji_t *self);

/// @brief 推进不完整帧的接收超时计时。
/// @param self [in,out] 协议对象。
/// @param elapsed_us [in] 距上一次调用经过的微秒数；传入 0 时不做任何动作。
/// @return 成功时返回 0；对象非法时返回 `EINVAL`。
error_t dji_on_step(dji_t self, uint32_t elapsed_us);

/// @brief 将收到的字节送入 DJI 帧解析器。
/// @param self [in,out] 协议对象。
/// @param data [in] 收到的字节；仅当 len 为 0 时才允许为 NULL。
/// @param len [in] 接收到的字节数。
/// @return 成功时返回 0；输入非法时返回 `EINVAL`。
error_t dji_on_recv(dji_t self, const uint8_t *data, uint32_t len);

/// @brief 使用最后收到的命令元数据发送一个应答帧。
/// @param self [in,out] 协议对象。
/// @param data [in] 应答负载；仅当 len 为 0 时才允许为 NULL。
/// @param len [in] 应答负载的字节数。
/// @return 成功时返回 0；在接受请求之前返回 `ENODEV`；输入或长度非法时返回
///         `EINVAL`；未配置发送钩子时返回 `ENODEV`。
error_t dji_echo(dji_t self, const void *data, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif /* _DJI_H_ */
