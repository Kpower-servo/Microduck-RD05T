/// @file  test_main.c
/// @brief 非易失存储组件 SIL 测试。
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "compat.h"
#include "nvstore.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while(0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

static uint32_t g_cache[16];
static uint32_t g_erase_count;
static uint32_t g_write_count;
static uint8_t g_flash[2][64];
static uint8_t g_instance_flash[2][2][64];
static uint32_t g_fail_write_at;
static bool g_fail_erase;

#pragma pack(push, 1)
struct test_bank_tail
{
    uint16_t magic;
    uint32_t index;
    uint16_t crc;
};
#pragma pack(pop)

/// @brief 计算独立的测试用 CRC16 参考值。
/// @param crc  CRC 累加器的初始值。
/// @param data [in] 需要折算进 CRC 的字节数据。
/// @param len  字节数。
/// @return 更新后的 CRC16 值。
static uint16_t _test_crc16_update(uint16_t crc, const void *data, uint32_t len)
{
    const uint8_t *bytes = (const uint8_t *)data;

    for (uint32_t i = 0U; i < len; i++)
    {
        crc ^= bytes[i];
        for (uint8_t bit = 0U; bit < 8U; bit++)
        {
            crc = (crc & 1U) ? (uint16_t)((crc >> 1U) ^ 0xA001U)
                             : (uint16_t)(crc >> 1U);
        }
    }
    return crc;
}

/// @brief 构造一个用于序号选择测试的有效存储区。
/// @param bank    [out] 64 字节的 Flash 存储区缓冲区。
/// @param payload 写入偏移 0 处的载荷字。
/// @param index   存储区序号。
static void _prepare_test_bank(uint8_t bank[64], uint32_t payload, uint32_t index)
{
    struct test_bank_tail tail = {
        .magic = 0x6666U,
        .index = index,
        .crc = 0U,
    };
    uint16_t crc;

    (void)memset(bank, 0xFF, 64U);
    (void)memcpy(bank, &payload, sizeof(payload));
    crc = _test_crc16_update(0xFFFFU, bank, sizeof(payload));
    crc = _test_crc16_update(crc, &tail,
                             (uint32_t)offsetof(struct test_bank_tail, crc));
    tail.crc = crc;
    (void)memcpy(&bank[64U - sizeof(tail)], &tail, sizeof(tail));
}

/// @brief 模拟一次同步 Flash 擦除操作。
/// @param addr 擦除区域的起始地址。
/// @param len  擦除长度，单位字节。
/// @return 成功返回 0，g_fail_erase 被置位时返回 -1。
static int32_t _mock_erase(uintptr_t addr, uint32_t len)
{
    g_erase_count++;
    if (g_fail_erase)
    {
        return -1;
    }
    (void)memset((void *)addr, 0xFF, len);
    return 0;
}

/// @brief 模拟一次同步 Flash 写入操作。
/// @param addr 目标地址。
/// @param data [in] 待写入的字节数据，仅在回调返回前有效。
/// @param len  写入长度，单位字节。
/// @return 成功返回 0，g_fail_write_at 与 g_write_count 匹配时返回 -1。
static int32_t _mock_write(uintptr_t addr, const uint8_t *data, uint32_t len)
{
    g_write_count++;
    if ((g_fail_write_at != 0U) && (g_write_count == g_fail_write_at))
    {
        return -1;
    }
    (void)memcpy((void *)addr, data, len);
    return 0;
}

/// @brief 不借助测试 CRC 辅助函数，校验一份固定的小端存储区镜像。
static bool test_fixed_crc_bank_vector(void)
{
    struct nvstore store;
    uint32_t cache = 0U;
    struct nvstore_config config = {
        .bank1_addr = (uintptr_t)g_flash[0],
        .bank2_addr = (uintptr_t)g_flash[1],
        .bank_size = sizeof(g_flash[0]),
        .cache = &cache,
        .cache_size = sizeof(cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };
    static const uint8_t payload[4] = {0x78U, 0x56U, 0x34U, 0x12U};
    static const uint8_t tail[8] = {
        0x66U, 0x66U, 0x01U, 0x00U, 0x00U, 0x00U, 0x14U, 0xB1U};

    (void)memset(g_flash, 0xFF, sizeof(g_flash));
    (void)memcpy(g_flash[0], payload, sizeof(payload));
    (void)memcpy(&g_flash[0][sizeof(g_flash[0]) - sizeof(tail)],
                 tail, sizeof(tail));
    ASSERT(nvstore_init(&store, &config) == 0, "initialize fixed vector");
    ASSERT(nvstore_read(&store) == 0, "fixed CRC bank accepted");
    ASSERT(cache == 0x12345678UL, "fixed bank payload restored");

    g_flash[0][sizeof(g_flash[0]) - 1U] ^= 0x01U;
    cache = UINT32_MAX;
    ASSERT(nvstore_read(&store) == ENODEV,
           "corrupted fixed CRC bank rejected");
    ASSERT(cache == 0U, "invalid-bank fallback clears cache");

    PASS("fixed_crc_bank_vector");
    return true;
}

/// @brief 保持两个存储实例及其持久化存储区完全独立。
static bool test_multiple_instances(void)
{
    struct nvstore first;
    struct nvstore second;
    uint32_t first_cache = 0x11111111UL;
    uint32_t second_cache = 0x22222222UL;
    const struct nvstore_config first_config = {
        .bank1_addr = (uintptr_t)g_instance_flash[0][0],
        .bank2_addr = (uintptr_t)g_instance_flash[0][1],
        .bank_size = sizeof(g_instance_flash[0][0]),
        .cache = &first_cache,
        .cache_size = sizeof(first_cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };
    const struct nvstore_config second_config = {
        .bank1_addr = (uintptr_t)g_instance_flash[1][0],
        .bank2_addr = (uintptr_t)g_instance_flash[1][1],
        .bank_size = sizeof(g_instance_flash[1][0]),
        .cache = &second_cache,
        .cache_size = sizeof(second_cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };

    (void)memset(g_instance_flash, 0xFF, sizeof(g_instance_flash));
    g_write_count = 0U;
    g_fail_write_at = 0U;
    ASSERT(nvstore_init(&first, &first_config) == 0 &&
           nvstore_init(&second, &second_config) == 0,
           "initialize independent stores");
    ASSERT(nvstore_write(&first) == 0 && nvstore_write(&second) == 0,
           "write both stores");
    first_cache = 0U;
    second_cache = 0U;
    ASSERT(nvstore_read(&second) == 0 && second_cache == 0x22222222UL,
           "restore second store");
    ASSERT(first_cache == 0U, "second read does not mutate first cache");
    ASSERT(nvstore_read(&first) == 0 && first_cache == 0x11111111UL,
           "restore first store");

    PASS("multiple_instances");
    return true;
}

/// @brief 新的有效尾部写入失败时，保留上一个有效存储区。
static bool test_tail_write_failure_fallback(void)
{
    struct nvstore store;
    uint32_t cache = 0x11111111UL;
    const struct nvstore_config config = {
        .bank1_addr = (uintptr_t)g_flash[0],
        .bank2_addr = (uintptr_t)g_flash[1],
        .bank_size = sizeof(g_flash[0]),
        .cache = &cache,
        .cache_size = sizeof(cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };

    (void)memset(g_flash, 0xFF, sizeof(g_flash));
    g_write_count = 0U;
    g_fail_write_at = 0U;
    ASSERT(nvstore_init(&store, &config) == 0, "initialize store");
    ASSERT(nvstore_write(&store) == 0, "commit first bank");
    cache = 0x22222222UL;
    g_fail_write_at = g_write_count + 2U;
    ASSERT(nvstore_write(&store) == ENODEV, "tail write failure propagated");
    g_fail_write_at = 0U;
    cache = 0U;
    ASSERT(nvstore_read(&store) == 0 && cache == 0x11111111UL,
           "previous valid bank survives failed tail commit");

    PASS("tail_write_failure_fallback");
    return true;
}

/// @brief 向上传递擦除与载荷写入的失败，并在其后恢复。
static bool test_flash_callback_failures(void)
{
    struct nvstore store;
    uint32_t cache = 0x12345678UL;
    const struct nvstore_config config = {
        .bank1_addr = (uintptr_t)g_flash[0],
        .bank2_addr = (uintptr_t)g_flash[1],
        .bank_size = sizeof(g_flash[0]),
        .cache = &cache,
        .cache_size = sizeof(cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };

    (void)memset(g_flash, 0x00, sizeof(g_flash));
    g_erase_count = 0U;
    g_write_count = 0U;
    g_fail_erase = true;
    g_fail_write_at = 0U;
    ASSERT(nvstore_init(&store, &config) == 0, "initialize erase failure case");
    ASSERT(nvstore_write(&store) == ENODEV, "erase failure propagated");
    ASSERT((g_erase_count == 1U) && (g_write_count == 0U),
           "erase failure stops before payload write");

    g_fail_erase = false;
    ASSERT(nvstore_write(&store) == 0, "write recovers after erase failure");

    (void)memset(g_flash, 0xFF, sizeof(g_flash));
    g_write_count = 0U;
    g_fail_write_at = 1U;
    ASSERT(nvstore_write(&store) == ENODEV, "payload failure propagated");
    ASSERT(g_write_count == 1U, "payload failure stops before validity tail");
    cache = 0U;
    ASSERT(nvstore_read(&store) == ENODEV,
           "failed payload write does not create a valid bank");

    cache = 0x87654321UL;
    g_fail_write_at = 0U;
    ASSERT(nvstore_write(&store) == 0, "write recovers after payload failure");
    cache = 0U;
    ASSERT((nvstore_read(&store) == 0) && (cache == 0x87654321UL),
           "recovered payload is readable");

    PASS("flash_callback_failures");
    return true;
}

/// @brief 初始化一个静态分配的存储对象。
static bool test_init(void)
{
    struct nvstore ns;
    struct nvstore_config cfg = {
        .bank1_addr = 0, .bank2_addr = 0x10000, .bank_size = 0x10000,
        .cache = g_cache, .cache_size = sizeof(g_cache),
        .on_flash_erase = _mock_erase, .on_flash_write = _mock_write,
    };
    ASSERT(nvstore_init(&ns, &cfg) == 0, "init ok");
    PASS("init");
    return true;
}

/// @brief 在带检查的断言模式下拒绝公开 API 的空指针输入。
static bool test_null(void)
{
    ASSERT(nvstore_init(NULL, NULL) == EINVAL, "null init");
    ASSERT(nvstore_read(NULL) == EINVAL, "null read");
    ASSERT(nvstore_write(NULL) == EINVAL, "null write");
    PASS("null");
    return true;
}

/// @brief 验证动态存储对象的所有权与借用缓存的生命周期。
static bool test_dynamic_lifecycle(void)
{
    uint32_t cache = 0x12345678UL;
    struct nvstore_config config = {
        .bank1_addr = (uintptr_t)g_flash[0],
        .bank2_addr = (uintptr_t)g_flash[1],
        .bank_size = sizeof(g_flash[0]),
        .cache = &cache,
        .cache_size = sizeof(cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };
    struct nvstore_config invalid = config;
    nvstore_t store;

    (void)memset(g_flash, 0xFF, sizeof(g_flash));
    store = nvstore_create(&config);
    ASSERT(store != NULL, "create succeeds");
    ASSERT(nvstore_create(NULL) == NULL, "NULL config returns NULL");
    ASSERT(store->config.cache == &cache,
           "created object retains borrowed cache pointer");
    invalid.cache_size = 0U;
    ASSERT(nvstore_create(&invalid) == NULL,
           "initialization failure returns NULL");
    ASSERT(nvstore_delete(NULL) == EINVAL, "NULL owner rejected");
    ASSERT(nvstore_delete(&store) == 0, "delete succeeds");
    ASSERT(store == NULL, "delete clears owned pointer");
    ASSERT(nvstore_delete(&store) == EINVAL, "NULL object rejected");

    cache = 0xA5A5A5A5UL;
    g_flash[0][0] = 0x5AU;
    ASSERT((cache == 0xA5A5A5A5UL) && (g_flash[0][0] == 0x5AU),
           "borrowed cache and flash storage remain caller-owned");

    PASS("dynamic_lifecycle");
    return true;
}

/// @brief 在两个存储区之间完成持久化、恢复、选择与回退。
static bool test_read_write_and_fallback(void)
{
    struct nvstore store;
    uint32_t cache[4] = {1U, 2U, 3U, 4U};
    struct nvstore_config config = {
        .bank1_addr = (uintptr_t)g_flash[0],
        .bank2_addr = (uintptr_t)g_flash[1],
        .bank_size = sizeof(g_flash[0]),
        .cache = cache,
        .cache_size = sizeof(cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };

    (void)memset(g_flash, 0xFF, sizeof(g_flash));
    g_erase_count = 0U;
    g_write_count = 0U;
    ASSERT(nvstore_init(&store, &config) == 0, "init");
    ASSERT(nvstore_write(&store) == 0, "first write");
    ASSERT(g_write_count == 2U, "payload and tail written");

    (void)memset(cache, 0, sizeof(cache));
    ASSERT(nvstore_read(&store) == 0, "first read");
    ASSERT(cache[0] == 1U && cache[3] == 4U, "first payload restored");

    cache[0] = 10U;
    cache[1] = 20U;
    cache[2] = 30U;
    cache[3] = 40U;
    ASSERT(nvstore_write(&store) == 0, "second write");
    (void)memset(cache, 0, sizeof(cache));
    ASSERT(nvstore_read(&store) == 0, "newest read");
    ASSERT(cache[0] == 10U && cache[3] == 40U, "newest payload restored");

    g_flash[1][0] ^= 0x01U;
    (void)memset(cache, 0, sizeof(cache));
    ASSERT(nvstore_read(&store) == 0, "fallback read");
    ASSERT(cache[0] == 1U && cache[3] == 4U, "corrupt newest falls back to older bank");

    PASS("read_write_and_fallback");
    return true;
}

/// @brief 拒绝发生回绕或相互重叠的存储区地址范围。
static bool test_address_validation(void)
{
    struct nvstore store;
    uint32_t cache = 0U;
    struct nvstore_config config = {
        .bank1_addr = UINTPTR_MAX - 8U,
        .bank2_addr = (uintptr_t)g_flash[1],
        .bank_size = 32U,
        .cache = &cache,
        .cache_size = sizeof(cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };

    ASSERT(nvstore_init(&store, &config) == EINVAL, "wrapping bank end rejected");
    config.bank1_addr = (uintptr_t)&g_flash[0][0];
    config.bank2_addr = (uintptr_t)&g_flash[0][16];
    ASSERT(nvstore_init(&store, &config) == EINVAL, "overlapping banks rejected");

    PASS("address_validation");
    return true;
}

/// @brief 当后续的初始化配置无效时，保留已初始化的实例。
static bool test_invalid_reinit_preserves_instance(void)
{
    struct nvstore store;
    uint32_t cache = 0x12345678UL;
    struct nvstore_config config = {
        .bank1_addr = (uintptr_t)g_flash[0],
        .bank2_addr = (uintptr_t)g_flash[1],
        .bank_size = sizeof(g_flash[0]),
        .cache = &cache,
        .cache_size = sizeof(cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };
    struct nvstore_config invalid = config;

    (void)memset(g_flash, 0xFF, sizeof(g_flash));
    ASSERT(nvstore_init(&store, &config) == 0, "initial init");
    invalid.bank2_addr = invalid.bank1_addr;
    ASSERT(nvstore_init(&store, &invalid) == EINVAL, "invalid reinit rejected");
    ASSERT(store.initialized &&
           store.config.bank1_addr == config.bank1_addr &&
           store.config.bank2_addr == config.bank2_addr,
           "failed reinit must preserve the live instance");
    ASSERT(nvstore_write(&store) == 0,
           "preserved instance remains operational after failed reinit");

    PASS("invalid_reinit_preserves_instance");
    return true;
}

/// @brief 用第二份独立的外部配置重新初始化。
static bool test_external_config_reinit(void)
{
    struct nvstore store;
    uint32_t first_cache = 0x11111111UL;
    uint32_t second_cache = 0x22222222UL;
    uint8_t first_bank_snapshot[64];
    const struct nvstore_config first_config = {
        .bank1_addr = (uintptr_t)g_flash[0],
        .bank2_addr = (uintptr_t)g_flash[1],
        .bank_size = sizeof(g_flash[0]),
        .cache = &first_cache,
        .cache_size = sizeof(first_cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };
    const struct nvstore_config second_config = {
        .bank1_addr = (uintptr_t)g_instance_flash[0][0],
        .bank2_addr = (uintptr_t)g_instance_flash[0][1],
        .bank_size = sizeof(g_instance_flash[0][0]),
        .cache = &second_cache,
        .cache_size = sizeof(second_cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };

    (void)memset(g_flash, 0xFF, sizeof(g_flash));
    (void)memset(g_instance_flash, 0xFF, sizeof(g_instance_flash));
    g_write_count = 0U;
    g_fail_write_at = 0U;
    ASSERT(nvstore_init(&store, &first_config) == 0,
           "initialize first external configuration");
    ASSERT(nvstore_write(&store) == 0, "commit first generation");
    (void)memcpy(first_bank_snapshot, g_flash[0], sizeof(first_bank_snapshot));

    ASSERT(nvstore_init(&store, &second_config) == 0,
           "initialize second external configuration");
    ASSERT(store.initialized &&
               (store.config.bank1_addr == second_config.bank1_addr),
           "second initialization establishes fresh runtime state");
    ASSERT(nvstore_write(&store) == 0, "commit second generation");
    ASSERT(memcmp(first_bank_snapshot, g_flash[0],
                  sizeof(first_bank_snapshot)) == 0,
           "second generation does not mutate first-generation bank");
    second_cache = 0U;
    ASSERT(nvstore_read(&store) == 0 && second_cache == 0x22222222UL,
           "second generation remains operational");

    PASS("external_config_reinit");
    return true;
}

/// @brief 验证序号回绕后仍能正确选出最新的存储区。
static bool test_sequence_wrap_selects_newest(void)
{
    struct nvstore store;
    uint32_t cache = 0U;
    struct nvstore_config config = {
        .bank1_addr = (uintptr_t)g_flash[0],
        .bank2_addr = (uintptr_t)g_flash[1],
        .bank_size = sizeof(g_flash[0]),
        .cache = &cache,
        .cache_size = sizeof(cache),
        .on_flash_erase = _mock_erase,
        .on_flash_write = _mock_write,
    };

    _prepare_test_bank(g_flash[0], 0x11111111UL, UINT32_MAX);
    _prepare_test_bank(g_flash[1], 0x22222222UL, 0U);
    ASSERT(nvstore_init(&store, &config) == 0, "init");
    ASSERT(nvstore_read(&store) == 0, "wrapped newest bank read");
    ASSERT(cache == 0x22222222UL, "index zero is newer than UINT32_MAX after wrap");

    cache = 0x33333333UL;
    ASSERT(nvstore_write(&store) == 0, "write after sequence wrap");
    cache = 0U;
    ASSERT(nvstore_read(&store) == 0, "read after wrapped write");
    ASSERT(cache == 0x33333333UL, "wrapped sequence advances and remains newest");

    PASS("sequence_wrap_selects_newest");
    return true;
}

/// @brief 穷举缓存长度，并验证恢复能力与双实例隔离。
static bool test_cache_size_and_instance_matrix(void)
{
    static uint8_t flash[2][2][64];
    static uint8_t cache[2][57];
    const uint32_t maximum_cache_size =
        (uint32_t)(sizeof(flash[0][0]) - sizeof(struct test_bank_tail));

    for (uint32_t cache_size = 0U;
         cache_size <= (maximum_cache_size + 1U);
         cache_size++)
    {
        struct nvstore first;
        struct nvstore second;
        struct nvstore_config first_config = {
            .bank1_addr = (uintptr_t)flash[0][0],
            .bank2_addr = (uintptr_t)flash[0][1],
            .bank_size = sizeof(flash[0][0]),
            .cache = cache[0],
            .cache_size = cache_size,
            .on_flash_erase = _mock_erase,
            .on_flash_write = _mock_write,
        };
        struct nvstore_config second_config = {
            .bank1_addr = (uintptr_t)flash[1][0],
            .bank2_addr = (uintptr_t)flash[1][1],
            .bank_size = sizeof(flash[1][0]),
            .cache = cache[1],
            .cache_size = cache_size,
            .on_flash_erase = _mock_erase,
            .on_flash_write = _mock_write,
        };
        const bool valid = (cache_size > 0U) &&
                           (cache_size <= maximum_cache_size);

        (void)memset(flash, 0xFF, sizeof(flash));
        for (uint32_t i = 0U; i < cache_size; i++)
        {
            cache[0][i] = (uint8_t)(i + 1U);
            cache[1][i] = (uint8_t)(0xA5U ^ i);
        }
        g_write_count = 0U;
        g_fail_write_at = 0U;
        ASSERT(nvstore_init(&first, &first_config) == (valid ? 0 : EINVAL),
               "first cache-size contract");
        ASSERT(nvstore_init(&second, &second_config) == (valid ? 0 : EINVAL),
               "second cache-size contract");

        if (!valid)
        {
            first_config.cache_size = 1U;
            second_config.cache_size = 1U;
            ASSERT(nvstore_init(&first, &first_config) == 0 &&
                   nvstore_init(&second, &second_config) == 0,
                   "valid initialization recovers after invalid size");
            continue;
        }

        ASSERT(nvstore_write(&first) == 0 && nvstore_write(&second) == 0,
               "both size-matrix instances persist");
        (void)memset(cache, 0, sizeof(cache));
        ASSERT(nvstore_read(&second) == 0 && nvstore_read(&first) == 0,
               "both size-matrix instances restore");
        for (uint32_t i = 0U; i < cache_size; i++)
        {
            ASSERT(cache[0][i] == (uint8_t)(i + 1U),
                   "first size-matrix payload isolated");
            ASSERT(cache[1][i] == (uint8_t)(0xA5U ^ i),
                   "second size-matrix payload isolated");
        }
    }

    PASS("cache_size_and_instance_matrix");
    return true;
}

static const test_t tests[] = {
    {"init", test_init},
    {"dynamic_lifecycle", test_dynamic_lifecycle},
    {"null", test_null},
    {"fixed_crc_bank_vector", test_fixed_crc_bank_vector},
    {"multiple_instances", test_multiple_instances},
    {"tail_write_failure_fallback", test_tail_write_failure_fallback},
    {"flash_callback_failures", test_flash_callback_failures},
    {"read_write_and_fallback", test_read_write_and_fallback},
    {"address_validation", test_address_validation},
    {"invalid_reinit_preserves_instance", test_invalid_reinit_preserves_instance},
    {"external_config_reinit", test_external_config_reinit},
    {"sequence_wrap_selects_newest", test_sequence_wrap_selects_newest},
    {"cache_size_and_instance_matrix", test_cache_size_and_instance_matrix},
};

/// @brief 运行全部非易失存储 SIL 用例。
int main(void)
{
    uint32_t pass = 0, fail = 0, total = sizeof(tests) / sizeof(tests[0]);
    printf("=== nvstore SIL Tests ===\n");
    for (uint32_t i = 0; i < total; i++)
    {
        printf("  [%lu/%lu] %s ... ", (unsigned long)(i+1), (unsigned long)total, tests[i].name);
        fflush(stdout);
        if (tests[i].fn()) pass++; else fail++;
    }
    printf("\n=== %lu/%lu passed", (unsigned long)pass, (unsigned long)total);
    if (fail) printf(", %lu FAILED", (unsigned long)fail);
    printf(" ===\n");
    return fail ? 1 : 0;
}
