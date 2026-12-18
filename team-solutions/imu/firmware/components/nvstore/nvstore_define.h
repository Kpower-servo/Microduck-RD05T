/// @file  nvstore_define.h
/// @brief 公开的非易失存储类型与常量。
#ifndef _NVSTORE_DEFINE_H_
#define _NVSTORE_DEFINE_H_

#include "nvstore_config.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#if !defined(__error_t_defined) && !defined(_ERROR_T_DEFINED)
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

/// @brief 双存储区非易失存储的运行时配置。
struct nvstore_config
{
    uintptr_t bank1_addr; ///< 调用方持有的、可直接读取的第一个存储区起始地址。
    uintptr_t bank2_addr; ///< 调用方持有的、可直接读取的第二个存储区起始地址。
    uint32_t bank_size; ///< 每个存储区的大小，单位字节，包含元数据尾部。
    void *cache; ///< 调用方持有的载荷缓冲区，在实例存活期间始终保留。
    uint32_t cache_size; ///< 载荷缓冲区大小，单位字节。
    /// @brief 在覆写之前同步擦除尚未擦除的目标存储区。
    /// @param addr [in] 目标存储区的起始地址。
    /// @param len [in] 擦除长度，单位字节。
    /// @return 擦除完成返回 0，失败返回非零。
    /// @note 回调期间不允许调用同一实例的 API。
    int32_t (*on_flash_erase)(uintptr_t addr, uint32_t len);
    /// @brief 同步写入载荷或元数据尾部。
    /// @param addr [in] 目标 Flash 地址。
    /// @param data [in] 调用本地的字节数据，仅在回调返回前有效。
    /// @param len [in] 写入长度，单位字节。
    /// @return 写入完成返回 0，失败返回非零。
    /// @note 回调期间不允许调用同一实例的 API。
    int32_t (*on_flash_write)(uintptr_t addr, const uint8_t *data, uint32_t len);
};

/// @brief 双存储区非易失存储对象。
typedef struct nvstore
{
    struct nvstore_config config;
    bool initialized;
} *nvstore_t;

#endif /* _NVSTORE_DEFINE_H_ */
