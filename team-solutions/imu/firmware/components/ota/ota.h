/// @file  ota.h
/// @brief 最小化的可复用 OTA 辅助接口。

#ifndef _OTA_H_
#define _OTA_H_

#include "ota_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化一个 OTA 实例。
/// @param self [in,out] 调用方持有的 OTA 对象。
/// @param config [in] 独立且由调用方持有的配置，将被复制进对象；
///        它不得位于 self 内部，回调目标必须
///        在对象的整个生命周期内保持有效。
/// @return 成功时返回 0；范围非法或必需的回调缺失时返回 `EINVAL`。
error_t ota_init(ota_t self, const struct ota_config *config);

/// @brief 分配并初始化一个 OTA 实例。
/// @param config [in] 独立且由调用方持有的配置，将被复制进对象；
///        回调目标仍归调用方所有。
/// @return 分配得到的对象指针；分配或初始化失败时返回 NULL。
ota_t ota_create(const struct ota_config *config);

/// @brief 释放动态分配的 OTA 实例。
/// @details 只有 `ota_create` 返回的对象才允许被删除。Flash 与回调资源
///          仍归调用方所有。
/// @param self [in,out] 所持有对象指针的地址；成功时被清空。
/// @return 成功时返回 0；参数或对象指针为 NULL 时返回 `EINVAL`。
error_t ota_delete(ota_t *self);

/// @brief 推进 OTA 等待计时器，超时后跳转到 APP。
/// @details 经过时间为零时，所有已初始化的状态都保持不变，也不
///          触发任何回调。app_timeout 为零时，在第一次经过时间为正
///          的步进中跳转。每次 WAIT 超时都尝试跳转一次；若跳转意外
///          返回，则不会自动重试。
/// @param self [in,out] OTA 对象。
/// @param elapsed_us [in] 距上一次调用经过的微秒数。
/// @return 成功时返回 0；状态非法时返回 `EINVAL`/`ENODEV`；
///         APP 跳转回调不可用或意外返回时返回 `ENODEV`。
error_t ota_on_step(ota_t self, uint32_t elapsed_us);

/// @brief 中止当前正在进行的传输并进入固件更新状态。
/// @param self [in,out] OTA 对象。
/// @return 成功时返回 0；输入非法时返回 `EINVAL`/`ENODEV`。
error_t ota_enter(ota_t self);

/// @brief 在擦除/写入之前设置固件总长度。
/// @param self [in,out] OTA 对象。
/// @param size [in] 固件长度，单位字节。
/// @return 成功时返回 0；否则返回 `EINVAL`、`ENODEV` 或 `ENOTSUP`。
error_t ota_firmware_size(ota_t self, uint32_t size);

/// @brief 擦除已配置的 APP Flash 区域。
/// @param self [in,out] OTA 对象。
/// @return 成功时返回 0；状态/参数错误时返回相应错误，Flash 擦除失败时返回 `ENODEV`。
error_t ota_firmware_erase(ota_t self);

/// @brief 写入一个固件块。
/// @details offset 必须等于已提交的进度，并且要按 flash_alignment 对齐。
///          非末尾块的长度必须是 flash_alignment 的整数倍；末尾块可以不足。
/// @param self [in,out] OTA 对象。
/// @param offset [in] 固件字节偏移。
/// @param data [in] 固件块数据，仅在 Flash 回调期间借用。
/// @param len [in] 固件块长度，单位字节。
/// @return 成功时返回 0；状态/形状错误时返回相应错误，Flash 写入失败时返回 `ENODEV`。
error_t ota_firmware_write(ota_t self, uint32_t offset, const uint8_t *data, uint32_t len);

/// @brief 获取当前的固件 MD5 缓冲区。
/// @param self [in] OTA 对象。
/// @return MD5 缓冲区指针；不可用时返回 NULL。
const uint8_t *ota_md5(ota_t self);

/// @brief 计算当前已写入的 APP 镜像的 MD5。
/// @details 所有已声明的固件字节必须事先提交完毕。
/// @param self [in,out] OTA 对象。
/// @return 成功时返回 0；状态错误时返回相应错误，镜像不完整时返回 `ENODEV`，
///         或返回摘要计算路径上的错误。
error_t ota_md5_update(ota_t self);

/// @brief 存储固件元数据，或重新启动 APP 等待流程。
/// @param self [in,out] OTA 对象。
/// @return 合法镜像进入或保持在 `WAIT` 时返回 0；状态错误时返回相应错误，
///         元数据或镜像重新校验失败时返回 `ENODEV`，
///         当前状态没有跳转转移时返回 `ENOTSUP`。
error_t ota_jump_app(ota_t self);

#ifdef __cplusplus
}
#endif

#endif /* _OTA_H_ */
