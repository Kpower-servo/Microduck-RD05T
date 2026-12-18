/// @file  nvstore.h
/// @brief 通用的双存储区非易失存储组件接口。

#ifndef _NVSTORE_H_
#define _NVSTORE_H_

#include "nvstore_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化一个存储实例。
/// @param self [in,out] 调用方持有的存储对象。
/// @param config [in] 独立的调用方配置，会被复制到对象中；它不得位于 self
///        内部，且缓存与回调目标必须在对象存活期间始终有效。
/// @return 成功返回 0，范围无效、区间重叠或回调无效时返回 `EINVAL`。
/// @note 仅在实例静止且不处于其 Flash 回调之中时才可重新初始化。
error_t nvstore_init(nvstore_t self, const struct nvstore_config * config);

/// @brief 分配并初始化一个存储实例。
/// @param config [in] 独立的调用方配置，会被复制到对象中；借用的缓存与回调
///        目标仍由调用方持有。
/// @return 成功时返回分配到的对象指针，分配或初始化失败时返回 NULL。
nvstore_t nvstore_create(const struct nvstore_config *config);

/// @brief 释放动态分配的存储实例。
/// @details 只有 `nvstore_create` 返回的对象才允许删除。调用方不得在存储回调
///          之中删除对象，也不得在其他执行上下文正在使用对象时删除。借用的
///          缓存与回调资源永远不会被释放。
/// @param self [in,out] 所持有对象指针的地址；成功后置为 NULL。
/// @return 成功返回 0，参数或对象指针为 NULL 时返回 `EINVAL`。
error_t nvstore_delete(nvstore_t *self);

/// @brief 将最新的有效存储区恢复到 RAM 缓存中。
/// @param self [in,out] 存储对象。
/// @return 成功返回 0，状态无效时返回 `EINVAL`/`ENODEV`，两个存储区都无效时
///         返回 `ENODEV`。
error_t nvstore_read(nvstore_t self);

/// @brief 将 RAM 缓存持久化到选定的 Flash 存储区。
/// @param self [in,out] 存储对象。
/// @return 成功返回 0，状态无效时返回 `EINVAL`/`ENODEV`，没有目标存储区时
///         返回 `ENODEV`，擦除、写入或回读校验失败时返回 `ENODEV`。
error_t nvstore_write(nvstore_t self);

#ifdef __cplusplus
}
#endif

#endif /* _NVSTORE_H_ */
