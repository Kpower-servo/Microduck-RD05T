/// @file  ota.c
/// @brief 最小化的可复用 OTA 辅助实现。

#include "ota.h"

#include <stdlib.h>
#include <string.h>

#include "md5.h"

/// @brief 丢弃一次未完成的传输，并保持在进入更新状态。
static void _ota_abort_transfer(ota_t self);

/// @brief 返回已配置的应用区域大小（含起止地址）。
static uint32_t _ota_app_size(ota_t self)
{
    if (self->config.app_base_addr > self->config.app_end_addr)
    {
        return 0UL;
    }

    return (uint32_t)(self->config.app_end_addr - self->config.app_base_addr + 1U);
}

/// @brief 校验 OTA 地址范围以及必需的回调。
static error_t _ota_config_validate(const struct ota_config *config)
{
    if ((config->app_base_addr == (uintptr_t)0U) ||
        (config->app_base_addr > config->app_end_addr))
    {
        return EINVAL;
    }
    if ((config->app_end_addr - config->app_base_addr) >= UINT32_MAX)
    {
        return EINVAL;
    }

    if ((config->on_flash_erase == NULL) ||
        (config->on_flash_write == NULL) ||
        (config->on_firmware_info_read == NULL) ||
        (config->on_firmware_info_write == NULL) ||
        (config->on_jump_app == NULL))
    {
        return EINVAL;
    }

    if ((config->flash_alignment == 0U) ||
        ((config->flash_alignment & (config->flash_alignment - 1U)) != 0U))
    {
        return EINVAL;
    }

    return 0;
}

/// @brief 将已存储的固件元数据与应用镜像进行校验。
/// @param out_length [out] 成功时接收校验通过的固件长度。
/// @param out_md5 [out] 成功时接收已存储的 16 字节 MD5 摘要。
static bool _ota_is_app_firmware_valid(ota_t self, uint32_t *out_length,
                                       uint8_t *out_md5)
{
    uint32_t firmware_length = 0UL;
    uint8_t stored_md5[16] = {0};
    uint8_t calc_md5[16];

    if (self->config.on_firmware_info_read == NULL)
    {
        return false;
    }

    self->config.on_firmware_info_read(&firmware_length, stored_md5);
    if ((firmware_length == 0UL) || (firmware_length > _ota_app_size(self)))
    {
        return false;
    }

    if (md5(calc_md5,
            (const void *)(uintptr_t)self->config.app_base_addr,
            firmware_length) != 0)
    {
        return false;
    }

    if (memcmp(calc_md5, stored_md5, sizeof(calc_md5)) != 0)
    {
        return false;
    }

    if (out_length != NULL)
    {
        *out_length = firmware_length;
    }
    if (out_md5 != NULL)
    {
        (void)memcpy(out_md5, stored_md5, 16U);
    }
    return true;
}

/// @brief 清除传输状态，并根据镜像有效性选择 ENTER 或 WAIT。
static void _ota_reset_runtime(ota_t self)
{
    _ota_abort_transfer(self);
    self->timeout_count = self->config.app_timeout;

    if (_ota_is_app_firmware_valid(self, &self->firmware_length,
                                    self->firmware_md5))
    {
        self->state = OTA_STATE_WAIT;
    }
}

error_t ota_init(ota_t self, const struct ota_config *config)
{
    OTA_ASSERT(self != NULL, EINVAL);
    OTA_ASSERT(config != NULL, EINVAL);

    error_t result = _ota_config_validate(config);
    if (result != 0)
    {
        return result;
    }

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;
    self->initialized = true;
    _ota_reset_runtime(self);
    return 0;
}

ota_t ota_create(const struct ota_config *config)
{
    ota_t self;

    if (config == NULL)
    {
        return NULL;
    }
    self = (ota_t)malloc(sizeof(struct ota));
    if (self == NULL)
    {
        return NULL;
    }
    if (ota_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t ota_delete(ota_t *self)
{
    OTA_ASSERT(self != NULL, EINVAL);
    OTA_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

error_t ota_on_step(ota_t self, uint32_t elapsed_us)
{
    OTA_ASSERT(self != NULL, EINVAL);

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (elapsed_us == 0U)
    {
        return 0;
    }
    if (self->state == OTA_STATE_WAIT)
    {
        if (elapsed_us < self->timeout_count)
        {
            self->timeout_count -= elapsed_us;
            return 0;
        }
        self->state = OTA_STATE_ENTER;
        if (self->config.on_jump_app != NULL)
        {
            self->config.on_jump_app(self->config.app_base_addr);
        }
        return ENODEV;
    }

    if ((self->state != OTA_STATE_BURN) &&
        (self->state != OTA_STATE_PREPARE))
    {
        return 0;
    }
    if (self->transfer_timeout == 0UL)
    {
        return 0;
    }
    if (elapsed_us < self->transfer_timeout)
    {
        self->transfer_timeout -= elapsed_us;
        return 0;
    }

    _ota_abort_transfer(self);
    return 0;
}

static void _ota_abort_transfer(ota_t self)
{
    self->state = OTA_STATE_ENTER;
    self->transfer_timeout = 0U;
    self->firmware_length = 0U;
    self->firmware_written = 0U;
    (void)memset(self->firmware_md5, 0, sizeof(self->firmware_md5));
}

error_t ota_enter(ota_t self)
{
    OTA_ASSERT(self != NULL, EINVAL);

    if (!self->initialized)
    {
        return ENODEV;
    }
    _ota_abort_transfer(self);
    return 0;
}

error_t ota_firmware_size(ota_t self, uint32_t size)
{
    OTA_ASSERT(self != NULL, EINVAL);

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (self->state != OTA_STATE_ENTER)
    {
        return ENOTSUP;
    }

    if ((size == 0UL) || (size > _ota_app_size(self)))
    {
        return EINVAL;
    }

    self->firmware_length = size;
    self->firmware_written = 0UL;
    self->transfer_timeout = self->config.transfer_timeout;
    self->state = OTA_STATE_PREPARE;
    return 0;
}

error_t ota_firmware_erase(ota_t self)
{
    OTA_ASSERT(self != NULL, EINVAL);

    int32_t erase_result;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (self->state != OTA_STATE_PREPARE)
    {
        return ENOTSUP;
    }

    if ((self->firmware_length == 0UL) || (self->firmware_length > _ota_app_size(self)))
    {
        return EINVAL;
    }

    erase_result = self->config.on_flash_erase(self->config.app_base_addr,
                                                self->firmware_length);
    if (erase_result != 0)
    {
        _ota_abort_transfer(self);
        return ENODEV;
    }

    self->state = OTA_STATE_BURN;
    self->firmware_written = 0UL;
    self->transfer_timeout = self->config.transfer_timeout;
    return 0;
}

error_t ota_firmware_write(ota_t self, uint32_t offset, const uint8_t *data, uint32_t len)
{
    OTA_ASSERT(self != NULL, EINVAL);
    OTA_ASSERT((data != NULL) || (len == 0UL), EINVAL);

    uint32_t write_len;
    uintptr_t write_addr;
    int32_t write_result;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (self->state != OTA_STATE_BURN)
    {
        return ENOTSUP;
    }

    if ((len == 0UL) || (offset != self->firmware_written) ||
        (offset >= self->firmware_length) ||
        (len > (self->firmware_length - offset)))
    {
        return EINVAL;
    }

    if ((offset & (self->config.flash_alignment - 1U)) != 0UL)
    {
        return EINVAL;
    }
    if (((len & (self->config.flash_alignment - 1U)) != 0UL) &&
        (len != (self->firmware_length - offset)))
    {
        return EINVAL;
    }

    write_len = len;

    write_addr = self->config.app_base_addr + offset;
    if ((write_len == 0UL) || (write_len > (self->config.app_end_addr - write_addr + 1UL)))
    {
        return EINVAL;
    }

    write_result = self->config.on_flash_write(write_addr, data, write_len);
    if (write_result != 0)
    {
        return ENODEV;
    }

    self->firmware_written += write_len;
    self->transfer_timeout = self->config.transfer_timeout;

    return 0;
}

const uint8_t *ota_md5(ota_t self)
{
    if ((self == NULL) || !self->initialized)
    {
        return NULL;
    }

    return self->firmware_md5;
}

error_t ota_md5_update(ota_t self)
{
    OTA_ASSERT(self != NULL, EINVAL);

    error_t result;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (self->state != OTA_STATE_BURN)
    {
        return ENOTSUP;
    }

    if ((self->firmware_length == 0UL) || (self->firmware_length > _ota_app_size(self)))
    {
        return EINVAL;
    }
    if (self->firmware_written != self->firmware_length)
    {
        return ENODEV;
    }

    result = md5(self->firmware_md5,
                 (const void *)(uintptr_t)self->config.app_base_addr,
                 self->firmware_length);
    if (result != 0)
    {
        return result;
    }

    self->state = OTA_STATE_CHECK;
    return 0;
}

error_t ota_jump_app(ota_t self)
{
    OTA_ASSERT(self != NULL, EINVAL);

    bool metadata_written;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (self->state == OTA_STATE_CHECK)
    {
        metadata_written = self->config.on_firmware_info_write(
            self->firmware_length, self->firmware_md5);
        if (!metadata_written)
        {
            return ENODEV;
        }
        _ota_reset_runtime(self);
        return (self->state == OTA_STATE_WAIT) ? 0 : ENODEV;
    }

    if (self->state == OTA_STATE_ENTER)
    {
        _ota_reset_runtime(self);
        return (self->state == OTA_STATE_WAIT) ? 0 : ENODEV;
    }

    if (self->state == OTA_STATE_WAIT)
    {
        self->timeout_count = self->config.app_timeout;
        return 0;
    }

    return ENOTSUP;
}
