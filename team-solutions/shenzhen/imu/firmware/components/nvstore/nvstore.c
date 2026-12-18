/// @file  nvstore.c
/// @brief 双存储区非易失存储实现。
#include "nvstore.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define NVSTORE_BANK_MAGIC ((uint16_t)0x6666u)

#pragma pack(push, 1)
struct nvstore_bank_tail
{
    uint16_t magic;
    uint32_t index;
    uint16_t crc;
};
#pragma pack(pop)

_Static_assert(sizeof(struct nvstore_bank_tail) == 8U,
               "nvstore bank tail size must remain fixed");
_Static_assert(offsetof(struct nvstore_bank_tail, index) == 2U,
               "nvstore bank index offset must remain fixed");
_Static_assert(offsetof(struct nvstore_bank_tail, crc) == 6U,
               "nvstore bank CRC offset must remain fixed");

/// @brief 计算存储区载荷的 CRC16。
/// @param crc  CRC 累加器的初始值。
/// @param data [in] 需要折算进 CRC 的载荷字节。
/// @param len  载荷长度，单位字节。
/// @return 更新后的 CRC16 值。
static uint16_t _nvstore_crc16_update(uint16_t crc, const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    for (uint32_t i = 0; i < len; i++)
    {
        crc ^= p[i];
        for (uint8_t bit = 0; bit < 8; bit++)
        {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xA001u) : (crc >> 1);
        }
    }
    return crc;
}

/// @brief 检查一段 Flash 区域是否已被完全擦除。
/// @param data [in] 待检查 Flash 区域的起始位置。
/// @param len  检查长度，单位字节。
/// @return 所有字节均为 0xFF 时返回 true，否则返回 false。
static bool _nvstore_is_erased(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    for (uint32_t i = 0; i < len; i++)
    {
        if (p[i] != 0xFFu)
            return false;
    }
    return true;
}

/// @brief 在首次使用前校验存储配置。
/// @param config [in] 待检查的调用方配置。
/// @return 配置可用时返回 true，否则返回 false。
static bool _nvstore_config_valid(const struct nvstore_config * config)
{
    if ((config->cache == NULL) ||
        (config->on_flash_erase == NULL) ||
        (config->on_flash_write == NULL))
    {
        return false;
    }
    if ((config->bank_size <= sizeof(struct nvstore_bank_tail)) ||
        (config->cache_size == 0UL) ||
        (config->cache_size > (config->bank_size - sizeof(struct nvstore_bank_tail))))
    {
        return false;
    }
    if (config->bank1_addr == config->bank2_addr)
    {
        return false;
    }
    {
        uintptr_t b1_end;
        uintptr_t b2_end;

        if (((uintptr_t)(config->bank_size - 1UL) > (UINTPTR_MAX - config->bank1_addr)) ||
            ((uintptr_t)(config->bank_size - 1UL) > (UINTPTR_MAX - config->bank2_addr)))
        {
            return false;
        }
        b1_end = config->bank1_addr + config->bank_size - 1UL;
        b2_end = config->bank2_addr + config->bank_size - 1UL;
        if ((config->bank1_addr <= b2_end) && (config->bank2_addr <= b1_end))
        {
            return false;
        }
    }

    return true;
}

/// @brief 检查存储区是否包含有效的元数据与 CRC。
/// @param self      [in] 已初始化的存储实例。
/// @param bank_addr 待校验存储区的起始地址。
/// @return 存储区的魔数、序号与 CRC 相互一致时返回 true。
static bool _nvstore_bank_valid(const struct nvstore *self, uintptr_t bank_addr)
{
    const uint8_t *bank;
    struct nvstore_bank_tail tail;

    bank = (const uint8_t *)(uintptr_t)bank_addr;
    (void)memcpy(&tail,
                 (const void *)(uintptr_t)(bank_addr + self->config.bank_size - sizeof(tail)),
                 sizeof(tail));

    {
        uint16_t crc;

        crc = _nvstore_crc16_update(0xFFFFu, bank, self->config.cache_size);
        crc = _nvstore_crc16_update(crc, &tail,
                                    offsetof(struct nvstore_bank_tail, crc));
        return (tail.magic == NVSTORE_BANK_MAGIC) && (tail.crc == crc);
    }
}

/// @brief 查找最新的有效存储区地址。
/// @param self      [in] 已初始化的存储实例。
/// @param bank_addr [out] 接收最新有效存储区的起始地址。
/// @return 至少存在一个有效存储区时返回 true，否则返回 false。
static bool _nvstore_find_newest_bank_addr(const struct nvstore *self, uintptr_t *bank_addr)
{
    uintptr_t newest_addr = 0U;
    uint32_t newest_index = 0UL;
    bool found = false;

    for (uint32_t i = 0; i < 2UL; i++)
    {
        const uintptr_t current_bank_addr =
            (i == 0UL) ? self->config.bank1_addr : self->config.bank2_addr;
        struct nvstore_bank_tail bank_tail;

        (void)memcpy(&bank_tail,
                     (const void *)(uintptr_t)(current_bank_addr + self->config.bank_size - sizeof(bank_tail)),
                     sizeof(bank_tail));

        if (!_nvstore_bank_valid(self, current_bank_addr))
        {
            continue;
        }
        {
            const uint32_t distance = bank_tail.index - newest_index;

            if (!found || ((distance != 0UL) && (distance < 0x80000000UL)))
            {
                newest_addr = current_bank_addr;
                newest_index = bank_tail.index;
                found = true;
            }
        }
    }

    if (found)
    {
        *bank_addr = newest_addr;
    }
    return found;
}

/// @brief 查找最旧的存储区或第一个无效槽位的地址。
/// @param self      [in] 已初始化的存储实例。
/// @param bank_addr [out] 接收最旧的有效存储区或第一个无效槽位。
/// @return 选中了可用的存储区地址时返回 true，既没有有效槽位也没有无效槽位时
///         返回 false。
static bool _nvstore_find_oldest_bank_addr(const struct nvstore *self, uintptr_t *bank_addr)
{
    uintptr_t oldest_addr = 0U;
    uint32_t oldest_index = 0UL;
    bool found = false;

    for (uint32_t i = 0; i < 2UL; i++)
    {
        const uintptr_t current_bank_addr =
            (i == 0UL) ? self->config.bank1_addr : self->config.bank2_addr;
        struct nvstore_bank_tail bank_tail;

        (void)memcpy(&bank_tail,
                     (const void *)(uintptr_t)(current_bank_addr + self->config.bank_size - sizeof(bank_tail)),
                     sizeof(bank_tail));

        if (!_nvstore_bank_valid(self, current_bank_addr))
        {
            *bank_addr = current_bank_addr;
            return true;
        }
        {
            const uint32_t distance = oldest_index - bank_tail.index;

            if (!found || ((distance != 0UL) && (distance < 0x80000000UL)))
            {
                oldest_addr = current_bank_addr;
                oldest_index = bank_tail.index;
                found = true;
            }
        }
    }

    if (found)
    {
        *bank_addr = oldest_addr;
    }
    return found;
}

error_t nvstore_init(nvstore_t self, const struct nvstore_config * config)
{
    NVSTORE_ASSERT(self != NULL, EINVAL);
    NVSTORE_ASSERT(config != NULL, EINVAL);

    if (!_nvstore_config_valid(config))
    {
        return EINVAL;
    }

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;
    self->initialized = true;
    return 0;
}

nvstore_t nvstore_create(const struct nvstore_config *config)
{
    nvstore_t self;

    if (config == NULL)
    {
        return NULL;
    }
    self = (nvstore_t)malloc(sizeof(struct nvstore));
    if (self == NULL)
    {
        return NULL;
    }
    if (nvstore_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t nvstore_delete(nvstore_t *self)
{
    NVSTORE_ASSERT(self != NULL, EINVAL);
    NVSTORE_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

error_t nvstore_read(nvstore_t self)
{
    NVSTORE_ASSERT(self != NULL, EINVAL);

    uintptr_t newest_addr;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (_nvstore_find_newest_bank_addr(self, &newest_addr))
    {
        memcpy(self->config.cache, (const void *)(uintptr_t)newest_addr, self->config.cache_size);
        return 0;
    }

    memset(self->config.cache, 0, self->config.cache_size);
    return ENODEV;
}

error_t nvstore_write(nvstore_t self)
{
    NVSTORE_ASSERT(self != NULL, EINVAL);

    uintptr_t newest_addr;
    uintptr_t target_addr;
    uintptr_t tail_addr;
    bool has_newest;
    struct nvstore_bank_tail tail;

    if (!self->initialized)
    {
        return ENODEV;
    }
    has_newest = _nvstore_find_newest_bank_addr(self, &newest_addr);
    if (!_nvstore_find_oldest_bank_addr(self, &target_addr))
    {
        return ENODEV;
    }

    tail.magic = NVSTORE_BANK_MAGIC;
    if (has_newest)
    {
        struct nvstore_bank_tail newest_tail;
        (void)memcpy(&newest_tail,
                     (const void *)(uintptr_t)(newest_addr + self->config.bank_size - sizeof(newest_tail)),
                     sizeof(newest_tail));
        tail.index = newest_tail.index + 1UL;
    }
    else
    {
        tail.index = 1UL;
    }
    {
        uint16_t crc;

        crc = _nvstore_crc16_update(0xFFFFu, self->config.cache,
                                    self->config.cache_size);
        tail.crc = _nvstore_crc16_update(crc, &tail,
                                        offsetof(struct nvstore_bank_tail, crc));
    }
    tail_addr = target_addr + self->config.bank_size - sizeof(tail);

    if (!_nvstore_is_erased((const void *)(uintptr_t)target_addr,
                            self->config.bank_size))
    {
        if (self->config.on_flash_erase(target_addr,
                                        self->config.bank_size) != 0)
        {
            return ENODEV;
        }
    }
    if (self->config.on_flash_write(target_addr,
                                    (const uint8_t *)self->config.cache,
                                    self->config.cache_size) != 0)
    {
        return ENODEV;
    }
    if (self->config.on_flash_write(tail_addr,
                                    (const uint8_t *)&tail,
                                    sizeof(tail)) != 0)
    {
        return ENODEV;
    }

    {
        struct nvstore_bank_tail readback;
        (void)memcpy(&readback, (const void *)(uintptr_t)tail_addr,
                     sizeof(readback));
        if ((readback.magic != tail.magic) ||
            (readback.index != tail.index) ||
            (readback.crc != tail.crc) ||
            !_nvstore_bank_valid(self, target_addr))
        {
            return ENODEV;
        }
    }

    return 0;
}
