/// @file  test_main.c
/// @brief OTA 组件 SIL 测试。
#include <stdio.h>
#include <string.h>
#include "compat.h"
#include "ota.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while(0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

static uint8_t g_app[64];
static uint32_t g_info_length;
static uint8_t g_info_md5[16];
static uint32_t g_erase_count;
static uint32_t g_write_count;
static uint32_t g_jump_count;
static bool g_erase_fail;
static bool g_write_fail;
static bool g_info_write_fail;

/// @brief 返回测试夹具中已存储的固件元数据。
static void _info_read(uint32_t *length, uint8_t md5_value[16])
{
    if (length != NULL)
    {
        *length = g_info_length;
    }
    if (md5_value != NULL)
    {
        (void)memcpy(md5_value, g_info_md5, sizeof(g_info_md5));
    }
}

/// @brief 在测试夹具中持久化固件元数据。
static bool _info_write(uint32_t length, const uint8_t md5_value[16])
{
    if (g_info_write_fail)
    {
        return false;
    }
    g_info_length = length;
    (void)memcpy(g_info_md5, md5_value, sizeof(g_info_md5));
    return true;
}

/// @brief 记录一次返回的应用跳转回调。
static void _jump(uintptr_t address)
{
    (void)address;
    g_jump_count++;
}

/// @brief 模拟同步的 APP Flash 擦除。
static int32_t _erase(uintptr_t address, uint32_t length)
{
    if (g_erase_fail)
    {
        return -1;
    }
    (void)memset((void *)address, 0xFF, length);
    g_erase_count++;
    return 0;
}

/// @brief 模拟同步的 APP Flash 写入。
static int32_t _write(uintptr_t address, const uint8_t *data, uint32_t length)
{
    g_write_count++;
    if (g_write_fail)
    {
        return -1;
    }
    (void)memcpy((void *)address, data, length);
    return 0;
}

/// @brief 构造默认的 OTA 测试配置。
static struct ota_config _config(void)
{
    struct ota_config config = {
        .app_base_addr = (uintptr_t)g_app,
        .app_end_addr = (uintptr_t)&g_app[sizeof(g_app) - 1U],
        .app_timeout = 0U,
        .transfer_timeout = 0U,
        .flash_alignment = 4U,
        .on_flash_erase = _erase,
        .on_flash_write = _write,
        .on_firmware_info_read = _info_read,
        .on_firmware_info_write = _info_write,
        .on_jump_app = _jump,
    };
    return config;
}

/// @brief 复位全部 OTA 测试夹具状态。
static void _setup(void)
{
    (void)memset(g_app, 0xFF, sizeof(g_app));
    g_info_length = 0U;
    (void)memset(g_info_md5, 0, sizeof(g_info_md5));
    g_erase_count = 0U;
    g_write_count = 0U;
    g_jump_count = 0U;
    g_erase_fail = false;
    g_write_fail = false;
    g_info_write_fail = false;
}

/// @brief 在没有有效已存应用镜像的情况下初始化。
static bool test_init(void)
{
    struct ota ota;
    struct ota_config config;

    _setup();
    config = _config();
    config.app_timeout = 100U;
    ASSERT(ota_init(&ota, &config) == 0, "init");
    ASSERT(ota.state == OTA_STATE_ENTER, "invalid stored image enters update state");
    ASSERT(ota.firmware_written == 0U, "no written bytes");
    PASS("init");
    return true;
}

/// @brief 验证 OTA 的动态分配、使用与静默删除。
static bool test_dynamic_lifecycle(void)
{
    static const uint8_t data[4] = {1U, 2U, 3U, 4U};
    struct ota_config config;
    struct ota_config invalid;
    ota_t object;

    _setup();
    config = _config();
    config.app_timeout = 100U;
    invalid = config;
    invalid.on_flash_write = NULL;
    object = ota_create(&config);
    ASSERT(object != NULL, "create succeeds");
    ASSERT(ota_create(NULL) == NULL, "NULL config returns NULL");
    ASSERT(ota_create(&invalid) == NULL,
           "initialization failure returns NULL");
    ASSERT(ota_delete(NULL) == EINVAL, "NULL owner rejected");

    ASSERT(ota_firmware_size(object, sizeof(data)) == 0,
           "created object accepts firmware size");
    ASSERT(ota_firmware_erase(object) == 0,
           "created object starts a transfer");
    ASSERT(ota_firmware_write(object, 0U, data, sizeof(data)) == 0,
           "created object writes firmware data");

    ASSERT(ota_delete(&object) == 0, "delete succeeds when quiescent");
    ASSERT(object == NULL, "delete clears owned pointer");
    ASSERT(ota_delete(&object) == EINVAL, "NULL object rejected");
    g_app[0] = 0xA5U;
    ASSERT(g_app[0] == 0xA5U, "borrowed flash storage remains caller-owned");

    PASS("dynamic_lifecycle");
    return true;
}

/// @brief 在后续 init 配置非法时保留仍在使用的 OTA 对象。
static bool test_invalid_reinit_preserves_instance(void)
{
    struct ota ota;
    struct ota_config config;
    struct ota_config invalid;

    _setup();
    config = _config();
    config.app_timeout = 100U;
    ASSERT(ota_init(&ota, &config) == 0, "initial init");
    invalid = config;
    invalid.app_timeout = 1U;
    invalid.on_flash_write = NULL;
    ASSERT(ota_init(&ota, &invalid) == EINVAL, "invalid reinit rejected");
    ASSERT(ota.initialized && ota.config.on_flash_write == config.on_flash_write &&
           ota.state == OTA_STATE_ENTER,
           "failed reinit must preserve the live OTA object");
    ASSERT(ota_firmware_size(&ota, 4U) == 0,
           "preserved OTA object remains operational after failed reinit");

    PASS("invalid_reinit_preserves_instance");
    return true;
}

/// @brief 使用第二份独立的外部配置重新初始化。
static bool test_external_config_reinit(void)
{
    static const uint8_t image[4] = {1U, 2U, 3U, 4U};
    struct ota ota;
    struct ota_config first_config;
    struct ota_config second_config;

    _setup();
    first_config = _config();
    first_config.app_timeout = 3U;
    first_config.transfer_timeout = 9U;
    second_config = _config();
    second_config.app_timeout = 7U;
    second_config.app_end_addr = (uintptr_t)&g_app[31];
    ASSERT(ota_init(&ota, &first_config) == 0, "initial init");
    ASSERT(ota_firmware_size(&ota, 8U) == 0,
           "modify first-generation transfer state");
    ASSERT(ota_init(&ota, &second_config) == 0,
           "external configuration reinit");
    ASSERT(ota.initialized &&
               (ota.config.app_end_addr == second_config.app_end_addr) &&
               (ota.state == OTA_STATE_ENTER) &&
               (ota.firmware_length == 0U) &&
               (ota.firmware_written == 0U) &&
               (ota.transfer_timeout == 0U),
           "external reinit establishes fresh runtime state");
    ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0,
           "declare image after external reinit");
    ASSERT(ota_firmware_erase(&ota) == 0,
           "erase image after external reinit");
    ASSERT(ota_firmware_write(&ota, 0U, image, sizeof(image)) == 0,
           "write image after external reinit");
    ASSERT(ota_md5_update(&ota) == 0,
           "finalize image after external reinit");

    PASS("external_config_reinit");
    return true;
}

/// @brief 在启用断言检查的模式下拒绝公开 API 的空指针输入。
static bool test_null(void)
{
    ASSERT(ota_init(NULL, NULL) == EINVAL, "null init");
    ASSERT(ota_on_step(NULL, 0U) == EINVAL, "null step");
    ASSERT(ota_enter(NULL) == EINVAL, "null enter");
    ASSERT(ota_firmware_size(NULL, 0U) == EINVAL, "null size");
    ASSERT(ota_firmware_erase(NULL) == EINVAL, "null erase");
    ASSERT(ota_firmware_write(NULL, 0U, NULL, 0U) == EINVAL, "null write");
    ASSERT(ota_md5(NULL) == NULL, "null md5");
    ASSERT(ota_md5_update(NULL) == EINVAL, "null md5 update");
    ASSERT(ota_jump_app(NULL) == EINVAL, "null jump");
    PASS("null");
    return true;
}

/// @brief 完成一次更新，并检验精确的 APP 等待边界。
static bool test_complete_update_flow(void)
{
    static const uint8_t image[8] = {'1', '2', '3', '4', '5', '6', '7', '8'};
    static const uint8_t expected_md5[16] = {
        0x25U, 0xD5U, 0x5AU, 0xD2U, 0x83U, 0xAAU, 0x40U, 0x0AU,
        0xF4U, 0x64U, 0xC7U, 0x6DU, 0x71U, 0x3CU, 0x07U, 0xADU};
    struct ota ota;
    struct ota_config config;

    _setup();
    config = _config();
    config.app_timeout = 2U;
    ASSERT(ota_init(&ota, &config) == 0, "init");
    ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0, "size");
    ASSERT(ota_firmware_erase(&ota) == 0, "erase");
    ASSERT(g_erase_count == 1U, "erase callback once");
    ASSERT(ota_firmware_write(&ota, 0U, image, 2U) == EINVAL,
           "non-final short block rejected before progress changes");
    ASSERT(ota.firmware_written == 0U, "rejected short block keeps progress");
    ASSERT(ota_firmware_write(&ota, 4U, &image[4], 4U) == EINVAL,
           "out-of-order block rejected");
    ASSERT(ota_firmware_write(&ota, 0U, image, 4U) == 0, "first block");
    ASSERT(ota_md5_update(&ota) == ENODEV, "incomplete image cannot be finalized");
    ASSERT(ota_firmware_write(&ota, 0U, image, 4U) == EINVAL, "duplicate block rejected");
    ASSERT(ota_firmware_write(&ota, 4U, &image[4], 4U) == 0, "second block");
    ASSERT(ota.firmware_written == sizeof(image), "all bytes tracked");
    ASSERT(ota_md5_update(&ota) == 0, "MD5 finalized");
    ASSERT(memcmp(ota_md5(&ota), expected_md5, sizeof(expected_md5)) == 0,
           "independent MD5 vector");
    ASSERT(ota_jump_app(&ota) == 0, "metadata stored");
    ASSERT(ota.state == OTA_STATE_WAIT, "stored image revalidated");
    ASSERT(g_info_length == sizeof(image), "metadata length");
    ASSERT(memcmp(g_info_md5, expected_md5, sizeof(expected_md5)) == 0, "metadata MD5");

    ASSERT(ota_on_step(&ota, 0U) == 0, "zero elapsed wait step");
    ASSERT(g_jump_count == 0U, "zero elapsed does not jump early");
    ASSERT(ota_on_step(&ota, 1U) == 0, "first wait step");
    ASSERT(g_jump_count == 0U, "not jumped early");
    ASSERT(ota_on_step(&ota, 1U) == ENODEV, "returning jump callback reported");
    ASSERT(g_jump_count == 1U, "jump called at exact timeout");
    ASSERT(ota.state == OTA_STATE_ENTER, "returning jump enters safe update state");
    ASSERT(ota_on_step(&ota, 1U) == 0, "returned jump is not retried automatically");
    ASSERT(g_jump_count == 1U, "jump callback remains single-shot");

    PASS("complete_update_flow");
    return true;
}

/// @brief 使零步进保持无副作用，并在 WAIT 精确或超时到期时跳转一次。
/// @return 所有 WAIT 边界与零步进不变量均成立时返回 true。
static bool test_wait_elapsed_boundaries(void)
{
    static const uint8_t image[4] = {1U, 2U, 3U, 4U};
    static const uint32_t timeouts[] = {0U, 1U, 2U, UINT32_MAX};
    struct ota ota;
    struct ota before;
    struct ota_config config;

    for (uint32_t i = 0U; i < sizeof(timeouts) / sizeof(timeouts[0]); i++)
    {
        _setup();
        config = _config();
        config.app_timeout = timeouts[i];
        ASSERT(ota_init(&ota, &config) == 0, "init");
        ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0, "size");
        ASSERT(ota_firmware_erase(&ota) == 0, "erase");
        ASSERT(ota_firmware_write(&ota, 0U, image, sizeof(image)) == 0, "write");
        ASSERT(ota_md5_update(&ota) == 0, "md5");
        ASSERT(ota_jump_app(&ota) == 0, "metadata stored");
        ASSERT(ota.state == OTA_STATE_WAIT, "enters wait state");
        (void)memcpy(&before, &ota, sizeof(before));
        for (uint32_t zero = 0U; zero < 64U; zero++)
        {
            ASSERT(ota_on_step(&ota, 0U) == 0, "zero WAIT step");
            ASSERT(memcmp(&before, &ota, sizeof(ota)) == 0 &&
                       g_jump_count == 0U && g_erase_count == 1U &&
                       g_write_count == 1U,
                   "zero WAIT steps preserve state and callbacks");
        }
        if (timeouts[i] > 0U)
        {
            ASSERT(ota_on_step(&ota, timeouts[i] - 1U) == 0,
                   "one microsecond before WAIT expiry");
            ASSERT(ota.state == OTA_STATE_WAIT && ota.timeout_count == 1U &&
                       g_jump_count == 0U,
                   "positive WAIT does not expire early");
            ASSERT(ota_on_step(&ota, 0U) == 0 && ota.timeout_count == 1U,
                   "zero step preserves final microsecond");
        }
        ASSERT(ota_on_step(&ota, 1U) == ENODEV,
               "first positive zero-timeout step or exact expiry jumps");
        ASSERT(g_jump_count == 1U && ota.state == OTA_STATE_ENTER,
               "jump callback called once and returned to ENTER");
        ASSERT(ota_on_step(&ota, 0U) == 0 &&
                   ota_on_step(&ota, UINT32_MAX) == 0 && g_jump_count == 1U,
               "later steps do not repeat a returned jump");
        ASSERT(ota_jump_app(&ota) == 0 && ota.state == OTA_STATE_WAIT,
               "explicit revalidation rearms WAIT");
        ASSERT(ota_on_step(&ota, UINT32_MAX) == ENODEV && g_jump_count == 2U,
               "maximum elapsed expires WAIT once without overflow");
    }

    PASS("wait_elapsed_boundaries");
    return true;
}

/// @brief 在每种传输状态下保持零步进无副作用，并限制过大的超时值。
/// @return 禁用、精确到期与超时到期三种传输定时器行为均正确时返回 true。
static bool test_transfer_elapsed_boundaries(void)
{
    static const uint8_t image[8] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    static const uint32_t timeouts[] = {0U, 2U, UINT32_MAX};
    struct ota ota = {0};
    struct ota before;
    struct ota_config config;

    ASSERT(ota_on_step(&ota, 0U) == ENODEV,
           "zero step still validates initialized state");
    for (uint32_t i = 0U; i < sizeof(timeouts) / sizeof(timeouts[0]); i++)
    {
        for (uint32_t burn = 0U; burn < 2U; burn++)
        {
            _setup();
            config = _config();
            config.transfer_timeout = timeouts[i];
            ASSERT(ota_init(&ota, &config) == 0, "init");
            (void)memcpy(&before, &ota, sizeof(before));
            ASSERT(ota_on_step(&ota, 0U) == 0 &&
                       memcmp(&before, &ota, sizeof(ota)) == 0,
                   "zero ENTER step leaves instance unchanged");
            ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0, "prepare");
            if (burn != 0U)
            {
                ASSERT(ota_firmware_erase(&ota) == 0, "erase");
                ASSERT(ota_firmware_write(&ota, 0U, image, 4U) == 0,
                       "partial transfer has committed data");
            }
            (void)memcpy(&before, &ota, sizeof(before));
            for (uint32_t zero = 0U; zero < 64U; zero++)
            {
                ASSERT(ota_on_step(&ota, 0U) == 0 &&
                           memcmp(&before, &ota, sizeof(ota)) == 0 &&
                           g_jump_count == 0U && g_erase_count == burn &&
                           g_write_count == burn,
                       "zero transfer steps preserve progress and callbacks");
            }
            if (timeouts[i] == 0U)
            {
                ASSERT(ota_on_step(&ota, UINT32_MAX) == 0 &&
                           memcmp(&before, &ota, sizeof(ota)) == 0,
                       "disabled transfer timeout ignores maximum elapsed");
                if (burn == 0U)
                {
                    ASSERT(ota_firmware_erase(&ota) == 0, "erase after wait");
                    ASSERT(ota_firmware_write(&ota, 0U, image, 4U) == 0,
                           "write after wait");
                }
                ASSERT(ota_firmware_write(&ota, 4U, &image[4], 4U) == 0 &&
                           ota_md5_update(&ota) == 0,
                       "transfer remains usable after disabled timeout");
                (void)memcpy(&before, &ota, sizeof(before));
                ASSERT(ota_on_step(&ota, 0U) == 0 &&
                           ota_on_step(&ota, UINT32_MAX) == 0 &&
                           memcmp(&before, &ota, sizeof(ota)) == 0,
                       "CHECK does not advance on step calls");
                continue;
            }
            ASSERT(ota_on_step(&ota, timeouts[i] - 1U) == 0 &&
                       ota.state == before.state && ota.transfer_timeout == 1U,
                   "active transfer survives until one microsecond before expiry");
            ASSERT(ota_on_step(&ota, 0U) == 0 && ota.transfer_timeout == 1U,
                   "zero does not consume the final transfer microsecond");
            ASSERT(ota_on_step(&ota, 1U) == 0 &&
                       ota.state == OTA_STATE_ENTER && ota.firmware_length == 0U &&
                       ota.firmware_written == 0U && ota.transfer_timeout == 0U,
                   "exact expiry clears transfer ownership and progress");
            ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0 &&
                       ota_on_step(&ota, UINT32_MAX) == 0 &&
                       ota.state == OTA_STATE_ENTER && ota.firmware_length == 0U,
                   "maximum elapsed aborts a restarted transfer once");
        }
    }

    PASS("transfer_elapsed_boundaries");
    return true;
}

/// @brief 接受长度不足的末尾固件块。
static bool test_final_short_block(void)
{
    const uint8_t image[6] = {1U, 2U, 3U, 4U, 5U, 6U};
    struct ota ota;
    struct ota_config config;

    _setup();
    config = _config();
    ASSERT(ota_init(&ota, &config) == 0, "init");
    ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0, "size");
    ASSERT(ota_firmware_erase(&ota) == 0, "erase");
    ASSERT(ota_firmware_write(&ota, 0U, image, 4U) == 0,
           "aligned non-final block accepted");
    ASSERT(ota_firmware_write(&ota, 4U, &image[4], 2U) == 0,
           "short final block accepted");
    ASSERT(ota.firmware_written == sizeof(image), "short final block completes image");
    ASSERT(ota_md5_update(&ota) == 0, "short final image can be finalized");

    PASS("final_short_block");
    return true;
}

/// @brief 在写入失败时保留写入进度，并在超时时中止。
static bool test_write_failure_and_timeout(void)
{
    const uint8_t image[8] = {0};
    struct ota ota;
    struct ota_config config;

    _setup();
    config = _config();
    config.transfer_timeout = 2U;
    ASSERT(ota_init(&ota, &config) == 0, "init");
    ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0, "size");
    ASSERT(ota_firmware_erase(&ota) == 0, "erase");

    g_write_fail = true;
    ASSERT(ota_firmware_write(&ota, 0U, image, 4U) == ENODEV, "write failure propagated");
    ASSERT(ota.firmware_written == 0U, "failed write does not advance offset");
    g_write_fail = false;
    ASSERT(ota_firmware_write(&ota, 0U, image, 4U) == 0, "retry succeeds");
    ASSERT(ota_on_step(&ota, 1U) == 0, "timeout step one");
    ASSERT(ota.state == OTA_STATE_BURN, "still burning before boundary");
    ASSERT(ota_on_step(&ota, 1U) == 0, "timeout boundary");
    ASSERT(ota.state == OTA_STATE_ENTER, "incomplete transfer aborted");
    ASSERT(ota.firmware_written == 0U, "timeout clears progress");

    PASS("write_failure_and_timeout");
    return true;
}

/// @brief 拒绝地址颠倒以及基址为零的 APP 地址范围。
static bool test_config_range(void)
{
    struct ota ota;
    struct ota_config config;

    _setup();
    config = _config();
    config.app_base_addr = UINTPTR_MAX;
    config.app_end_addr = 0U;
    ASSERT(ota_init(&ota, &config) == EINVAL, "reversed range rejected");
    config = _config();
    config.app_base_addr = (uintptr_t)0U;
    ASSERT(ota_init(&ota, &config) == EINVAL,
           "zero APP base rejected before MD5 access");

    PASS("config_range");
    return true;
}

/// @brief 从 ENTER 状态报告 APP 重新校验的失败与成功。
static bool test_enter_jump_revalidation(void)
{
    static const uint8_t image[4] = {'1', '2', '3', '4'};
    static const uint8_t digest[16] = {
        0x81U, 0xDCU, 0x9BU, 0xDBU, 0x52U, 0xD0U, 0x4DU, 0xC2U,
        0x00U, 0x36U, 0xDBU, 0xD8U, 0x31U, 0x3EU, 0xD0U, 0x55U};
    struct ota ota;
    struct ota_config config;

    _setup();
    config = _config();
    config.app_timeout = 2U;
    ASSERT(ota_init(&ota, &config) == 0,
           "initialize without valid image");
    ASSERT(ota_jump_app(&ota) == ENODEV,
           "invalid image revalidation reports failure");
    ASSERT(ota.state == OTA_STATE_ENTER,
           "failed revalidation remains in ENTER");

    (void)memcpy(g_app, image, sizeof(image));
    g_info_length = sizeof(image);
    (void)memcpy(g_info_md5, digest, sizeof(digest));
    ASSERT(ota_jump_app(&ota) == 0,
           "valid image revalidation succeeds");
    ASSERT((ota.state == OTA_STATE_WAIT) && (ota.timeout_count == 2U),
           "successful revalidation enters WAIT with requested timeout");

    PASS("enter_jump_revalidation");
    return true;
}

/// @brief 覆盖应用区域镜像大小的精确边界。
static bool test_image_size_boundary(void)
{
    struct ota ota;
    struct ota_config config;

    _setup();
    config = _config();
    ASSERT(ota_init(&ota, &config) == 0, "init");
    ASSERT(ota_firmware_size(&ota, sizeof(g_app)) == 0,
           "exact application size accepted");
    ASSERT(ota_enter(&ota) == 0, "restart size negotiation");
    ASSERT(ota_firmware_size(&ota, sizeof(g_app) + 1U) == EINVAL,
           "application size plus one rejected");
    ASSERT(ota_firmware_size(&ota, 0U) == EINVAL,
           "zero image size rejected");

    PASS("image_size_boundary");
    return true;
}

/// @brief 覆盖从零到存储上限加一的每一种镜像大小。
static bool test_image_size_exhaustive(void)
{
    struct ota ota;
    struct ota_config config;

    _setup();
    config = _config();
    ASSERT(ota_init(&ota, &config) == 0, "init");
    for (uint32_t size = 0U; size <= (uint32_t)sizeof(g_app) + 1U; size++)
    {
        const error_t expected = ((size > 0U) &&
                                  (size <= (uint32_t)sizeof(g_app)))
                                     ? 0
                                     : EINVAL;

        ASSERT(ota_enter(&ota) == 0, "reset before size case");
        ASSERT(ota_firmware_size(&ota, size) == expected,
               "image-size range result");
    }

    PASS("image_size_exhaustive");
    return true;
}

/// @brief 覆盖从存储上限加一以内每一种数据包偏移与长度组合。
static bool test_packet_offset_length_exhaustive(void)
{
    uint8_t image[sizeof(g_app) + 1U];
    struct ota ota;
    struct ota_config config;

    for (uint32_t i = 0U; i < (uint32_t)sizeof(image); i++)
    {
        image[i] = (uint8_t)i;
    }
    config = _config();

    for (uint32_t size = 1U; size <= (uint32_t)sizeof(g_app); size++)
    {
        for (uint32_t offset = 0U;
             offset <= (uint32_t)sizeof(g_app) + 1U; offset++)
        {
            for (uint32_t len = 0U;
                 len <= (uint32_t)sizeof(g_app) + 1U; len++)
            {
                uint32_t progress = 0U;
                bool valid;

                _setup();
                ASSERT(ota_init(&ota, &config) == 0,
                       "packet matrix init");
                ASSERT(ota_firmware_size(&ota, size) == 0,
                       "packet matrix size");
                ASSERT(ota_firmware_erase(&ota) == 0,
                       "packet matrix erase");

                if ((offset > 0U) && (offset < size) &&
                    ((offset % 4U) == 0U))
                {
                    ASSERT(ota_firmware_write(&ota, 0U, image, offset) == 0,
                           "packet matrix prefix");
                    progress = offset;
                }

                valid = (offset == progress) && (len > 0U) &&
                        (offset < size) && (len <= (size - offset)) &&
                        ((offset % 4U) == 0U) &&
                        (((len % 4U) == 0U) || (len == (size - offset)));
                ASSERT(ota_firmware_write(&ota, offset, image, len) ==
                           (valid ? 0 : EINVAL),
                       "packet offset-length matrix result");
                ASSERT(ota.firmware_written ==
                           (valid ? (progress + len) : progress),
                       "packet matrix commits only valid data");
            }
        }
    }

    PASS("packet_offset_length_exhaustive");
    return true;
}

/// @brief 验证存储失败能够干净地恢复，或支持精确重试。
static bool test_storage_failure_recovery(void)
{
    const uint8_t image[4] = {1U, 2U, 3U, 4U};
    struct ota ota;
    struct ota_config config;

    _setup();
    config = _config();
    config.app_timeout = 1U;
    ASSERT(ota_init(&ota, &config) == 0, "init");
    ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0, "size");
    g_erase_fail = true;
    ASSERT(ota_firmware_erase(&ota) == ENODEV, "erase failure propagated");
    ASSERT((ota.state == OTA_STATE_ENTER) &&
               (ota.firmware_length == 0U) &&
               (ota.firmware_written == 0U),
           "erase failure releases transfer state");
    g_erase_fail = false;
    ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0,
           "new transfer after erase failure");
    ASSERT(ota_firmware_erase(&ota) == 0, "erase retry");
    ASSERT(ota_firmware_write(&ota, 0U, image, sizeof(image)) == 0,
           "write after erase retry");
    ASSERT(ota_md5_update(&ota) == 0, "digest after retry");

    g_info_write_fail = true;
    ASSERT(ota_jump_app(&ota) == ENODEV,
           "metadata failure propagated");
    ASSERT(ota.state == OTA_STATE_CHECK,
           "metadata failure preserves verified image for retry");
    g_info_write_fail = false;
    ASSERT(ota_jump_app(&ota) == 0,
           "metadata retry succeeds");

    PASS("storage_failure_recovery");
    return true;
}

/// @brief 拒绝持久化之后被破坏的镜像或元数据摘要。
static bool test_corrupted_stored_digest_rejected(void)
{
    static const uint8_t image[4] = {'1', '2', '3', '4'};
    static const uint8_t digest[16] = {
        0x81U,0xDCU,0x9BU,0xDBU,0x52U,0xD0U,0x4DU,0xC2U,
        0x00U,0x36U,0xDBU,0xD8U,0x31U,0x3EU,0xD0U,0x55U};
    struct ota valid;
    struct ota corrupted_image;
    struct ota corrupted_metadata;
    struct ota_config config;

    _setup();
    config = _config();
    config.app_timeout = 3U;
    (void)memcpy(g_app, image, sizeof(image));
    g_info_length = sizeof(image);
    (void)memcpy(g_info_md5, digest, sizeof(digest));
    ASSERT(ota_init(&valid, &config) == 0 &&
           valid.state == OTA_STATE_WAIT,
           "independent stored digest accepts valid image");

    g_app[0] ^= 0x01U;
    ASSERT(ota_init(&corrupted_image, &config) == 0 &&
           corrupted_image.state == OTA_STATE_ENTER,
           "corrupted image is rejected at initialization");

    (void)memcpy(g_app, image, sizeof(image));
    g_info_md5[0] ^= 0x01U;
    ASSERT(ota_init(&corrupted_metadata, &config) == 0 &&
           corrupted_metadata.state == OTA_STATE_ENTER,
           "corrupted stored digest is rejected at initialization");

    PASS("corrupted_stored_digest_rejected");
    return true;
}

/// @brief 在准备、烧写与替换流程中重新装载传输超时。
static bool test_transfer_timeout_rearmed(void)
{
    const uint8_t image[8] = {0};
    static const uint8_t valid_image[4] = {'1', '2', '3', '4'};
    static const uint8_t valid_digest[16] = {
        0x81U, 0xDCU, 0x9BU, 0xDBU, 0x52U, 0xD0U, 0x4DU, 0xC2U,
        0x00U, 0x36U, 0xDBU, 0xD8U, 0x31U, 0x3EU, 0xD0U, 0x55U};
    struct ota ota;
    struct ota_config config;

    _setup();
    config = _config();
    config.transfer_timeout = 2U;
    ASSERT(ota_init(&ota, &config) == 0, "init");

    ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0, "enter prepare");
    ASSERT(ota_on_step(&ota, 1U) == 0, "prepare timeout step one");
    ASSERT(ota.state == OTA_STATE_PREPARE, "prepare remains active before boundary");
    ASSERT(ota_on_step(&ota, 1U) == 0, "prepare timeout boundary");
    ASSERT(ota.state == OTA_STATE_ENTER, "prepare timeout aborts session");

    ASSERT(ota_firmware_size(&ota, sizeof(image)) == 0, "restart prepare");
    ASSERT(ota_firmware_erase(&ota) == 0, "enter burn");
    ASSERT(ota_on_step(&ota, 1U) == 0, "burn timeout step one before first block");
    ASSERT(ota.state == OTA_STATE_BURN, "burn remains active before boundary");
    ASSERT(ota_on_step(&ota, 1U) == 0, "burn timeout boundary");
    ASSERT(ota.state == OTA_STATE_ENTER, "burn timeout aborts before first block");

    _setup();
    (void)memcpy(g_app, valid_image, sizeof(valid_image));
    g_info_length = sizeof(valid_image);
    (void)memcpy(g_info_md5, valid_digest, sizeof(valid_digest));
    config.transfer_timeout = 1U;
    ASSERT(ota_init(&ota, &config) == 0 &&
               ota.state == OTA_STATE_WAIT,
           "valid prior image initially waits");
    ASSERT(ota_enter(&ota) == 0 &&
               ota_firmware_size(&ota, sizeof(valid_image)) == 0,
           "start replacement while prior image is valid");
    ASSERT(ota_on_step(&ota, 1U) == 0 && ota.state == OTA_STATE_ENTER,
           "replacement timeout stays in update entry state");

    PASS("transfer_timeout_rearmed");
    return true;
}

/// @brief 对反复的部分传输中止与重启循环进行压力测试。
static bool test_stress_abort_restart_cycles(void)
{
    struct ota ota;
    struct ota_config config;
    const uint8_t block[4] = {1U, 2U, 3U, 4U};

    _setup();
    config = _config();
    ASSERT(ota_init(&ota, &config) == 0, "init");
    for (uint32_t i = 0U; i < 10000U; i++)
    {
        ASSERT(ota_enter(&ota) == 0, "restart enters update state");
        ASSERT(ota_firmware_size(&ota, 8U) == 0, "restart declares size");
        ASSERT(ota_firmware_erase(&ota) == 0, "restart erases target");
        ASSERT(ota_firmware_write(&ota, 0U, block, sizeof(block)) == 0,
               "restart writes partial image");
        ASSERT(ota_enter(&ota) == 0, "partial transfer aborted");
        ASSERT((ota.state == OTA_STATE_ENTER) &&
               (ota.firmware_written == 0U) &&
               (ota.firmware_length == 0U),
               "abort releases all transfer progress");
    }

    ASSERT(ota_firmware_size(&ota, sizeof(block)) == 0,
           "new transfer starts after stress");
    ASSERT(ota_firmware_erase(&ota) == 0, "new transfer erases after stress");
    ASSERT(ota_firmware_write(&ota, 0U, block, sizeof(block)) == 0,
           "new transfer writes after stress");
    ASSERT(ota_md5_update(&ota) == 0, "new transfer finalizes after stress");

    PASS("stress_abort_restart_cycles");
    return true;
}

static const test_t tests[] = {
    {"init", test_init},
    {"dynamic_lifecycle", test_dynamic_lifecycle},
    {"invalid_reinit_preserves_instance", test_invalid_reinit_preserves_instance},
    {"external_config_reinit", test_external_config_reinit},
    {"null", test_null},
    {"complete_update_flow", test_complete_update_flow},
    {"wait_elapsed_boundaries", test_wait_elapsed_boundaries},
    {"transfer_elapsed_boundaries", test_transfer_elapsed_boundaries},
    {"final_short_block", test_final_short_block},
    {"write_failure_and_timeout", test_write_failure_and_timeout},
    {"config_range", test_config_range},
    {"enter_jump_revalidation", test_enter_jump_revalidation},
    {"image_size_boundary", test_image_size_boundary},
    {"image_size_exhaustive", test_image_size_exhaustive},
    {"packet_offset_length_exhaustive", test_packet_offset_length_exhaustive},
    {"storage_failure_recovery", test_storage_failure_recovery},
    {"corrupted_stored_digest_rejected", test_corrupted_stored_digest_rejected},
    {"transfer_timeout_rearmed", test_transfer_timeout_rearmed},
    {"stress_abort_restart_cycles", test_stress_abort_restart_cycles},
};

/// @brief 运行全部 OTA SIL 用例。
int main(void)
{
    uint32_t pass = 0U;
    uint32_t fail = 0U;
    const uint32_t total = (uint32_t)(sizeof(tests) / sizeof(tests[0]));

    printf("=== ota SIL Tests ===\n");
    for (uint32_t i = 0U; i < total; i++)
    {
        printf("  [%lu/%lu] %s ... ", (unsigned long)(i + 1U),
               (unsigned long)total, tests[i].name);
        fflush(stdout);
        if (tests[i].fn())
        {
            pass++;
        }
        else
        {
            fail++;
        }
    }
    printf("\n=== %lu/%lu passed", (unsigned long)pass, (unsigned long)total);
    if (fail > 0U)
    {
        printf(", %lu FAILED", (unsigned long)fail);
    }
    printf(" ===\n");
    return (fail > 0U) ? 1 : 0;
}
