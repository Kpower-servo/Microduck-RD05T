/// @file  utservo.h
/// @brief Unitree J288/S288 舵机协议接口。
#ifndef _UTSERVO_H_
#define _UTSERVO_H_

#include "utservo_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化一个 utservo 协议实例。
/// @param self   [in,out] 调用方持有的实例；重新初始化会覆盖全部已保存的状态。
/// @param config [in]     调用方持有的配置，将被复制进实例；返回后不再被引用。
/// @return 成功时返回 0；参数为 NULL 或电机 ID 超出范围时返回 `EINVAL`。
error_t utservo_init(utservo_t self, const struct utservo_config *config);

/// @brief 分配并初始化一个 utservo 协议实例。
/// @param config [in] 调用方持有的配置。
/// @return 分配得到的实例指针；分配或初始化失败时返回 NULL。
utservo_t utservo_create(const struct utservo_config *config);

/// @brief 释放动态分配的 utservo 实例。
/// @details 只有 `utservo_create` 返回的实例才允许被删除。
/// @param self [in,out] 所持有实例指针的地址；成功时被置为 NULL。
/// @return 成功时返回 0；参数或实例指针为 NULL 时返回 `EINVAL`。
error_t utservo_delete(utservo_t *self);

/// @brief 将舵机参数打包成一个 20 字节的命令帧。
/// @param cmd       [in]  期望的舵机命令值。
/// @param frame_buf [out] 输出缓冲区，必须至少能容纳 `UTSERVO_CMD_SIZE` 字节。
/// @param buf_size  [in]  `frame_buf` 的容量，单位字节。
/// @return 成功时返回 0；参数为 NULL 时返回 `EINVAL`；`buf_size` 小于
///         `UTSERVO_CMD_SIZE` 时返回 `ENOSPC`；`cmd->motor_id > 15` 时返回 `EDOM`。
error_t utservo_build_command(const struct utservo_command *cmd,
                              uint8_t *frame_buf,
                              uint32_t buf_size);

/// @brief 将一个 26 字节的应答帧解析为反馈描述符。
/// @param frame_buf [in]  收到的应答字节。
/// @param buf_size  [in]  `frame_buf` 中的字节数。
/// @param fb        [out] 解析得到的反馈值；仅在函数返回 0 时有效。
/// @return 成功时返回 0；参数为 NULL 时返回 `EINVAL`；`buf_size` 小于
///         `UTSERVO_RESP_SIZE` 时返回 `ENOSPC`；帧头或 CRC 校验失败时返回 `EINVAL`。
error_t utservo_parse_response(const uint8_t *frame_buf,
                               uint32_t buf_size,
                               struct utservo_feedback *fb);

/// @brief 对任意字节序列计算舵机 CRC32。
/// @details 采用多项式 0x04C11DB7、初值 0xFFFFFFFF 实现，
///          输入按 32 位小端字处理，每个字内部按 MSB 优先。
/// @param data     [in] 输入字节序列。
/// @param byte_len [in] 长度，单位字节；必须是 4 的整数倍。
/// @return CRC32 值。
uint32_t utservo_crc32(const uint8_t *data, uint32_t byte_len);

#ifdef __cplusplus
}
#endif

#endif /* _UTSERVO_H_ */
