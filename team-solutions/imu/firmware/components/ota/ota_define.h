/// @file  ota_define.h
/// @brief OTA 的公开状态、配置与实例类型。
#ifndef _OTA_DEFINE_H_
#define _OTA_DEFINE_H_

#include "ota_config.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#if !defined(__error_t_defined) && !defined(_ERROR_T_DEFINED)
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

typedef enum ota_state_t
{
    OTA_STATE_WAIT = 0U,
    OTA_STATE_ENTER,
    OTA_STATE_PREPARE,
    OTA_STATE_BURN,
    OTA_STATE_CHECK,
} ota_state_t;

struct ota_config
{
    uintptr_t app_base_addr; ///< 可直接读取的 APP 区域起始地址，不能为零。
    uintptr_t app_end_addr; ///< 可直接读取的 APP 区域结束地址（含）。
    uint32_t app_timeout; ///< WAIT 持续时间，单位微秒；0 表示在第一次经过时间为正的步进中跳转。
    uint32_t transfer_timeout; ///< PREPARE/BURN 的无动作超时时间，单位微秒；0 表示禁用。
    uint32_t flash_alignment; ///< 写入偏移与块长度所要求的对齐（2 的幂，默认 4）。
    /// @brief 在 `ota_firmware_erase` 期间擦除已声明的 APP 镜像范围。
    /// @param addr [in] APP 镜像的起始地址。
    /// @param len [in] 擦除长度，单位字节。
    /// @return 擦除完成时返回 0，失败时返回非零值。
    /// @note 该回调是同步的；禁止在回调中调用同实例的 API。
    int32_t (*on_flash_erase)(uintptr_t addr, uint32_t len);
    /// @brief 在 `ota_firmware_write` 期间写入一个已被接受的固件块。
    /// @param addr [in] 目标 APP 地址。
    /// @param data [in] 块数据，仅在本次调用返回前有效。
    /// @param len [in] 块长度，单位字节。
    /// @return 写入完成时返回 0，失败时返回非零值。
    /// @note 该回调是同步的；禁止在回调中调用同实例的 API。
    int32_t (*on_flash_write)(uintptr_t addr, const uint8_t *data, uint32_t len);
    /// @brief 在初始化与重新校验期间读取已存储的镜像元数据。
    /// @param length [out] 固件长度输出，单位字节，仅在本次调用期间有效。
    /// @param md5 [out] 16 字节摘要输出，仅在本次调用期间有效。
    /// @note 该回调是同步的；禁止在回调中调用同实例的 API。
    void (*on_firmware_info_read)(uint32_t *length, uint8_t md5[16]);
    /// @brief 在 `CHECK` 转移期间持久化已校验的镜像元数据。
    /// @param length [in] 已校验的固件长度，单位字节。
    /// @param md5 [in] 16 字节摘要，仅在本次调用返回前有效。
    /// @return 持久化完成时返回 true，失败时返回 false。
    /// @note 该回调是同步的；禁止在回调中调用同实例的 API。
    bool (*on_firmware_info_write)(uint32_t length, const uint8_t md5[16]);
    /// @brief 在 `WAIT` 定时器超时时跳转到有效的 APP 镜像。
    /// @param app_base_addr [in] APP 入口区域基地址。
    /// @note 该同步回调不得返回，也不得调用同实例的 API；
    ///       若意外返回，则以 `ENODEV` 上报。
    void (*on_jump_app)(uintptr_t app_base_addr);
};

typedef struct ota
{
    struct ota_config config;
    ota_state_t state;
    uint32_t timeout_count; ///< 跳转前剩余的 WAIT 时间，单位微秒。
    struct
    {
        uint32_t transfer_timeout; ///< 中止前剩余的 PREPARE/BURN 时间，单位微秒。
        uint32_t firmware_length;
        uint32_t firmware_written;
        uint8_t firmware_md5[16];
    };
    bool initialized;
} *ota_t;

#endif /* _OTA_DEFINE_H_ */
