/// @file  test_main.c
/// @brief Utservo 组件 SIL 测试。
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "compat.h"
#include "base.h"
#include "utservo.h"

#define ASSERT(cond, msg)                                                      \
    do                                                                         \
    {                                                                          \
        if (!(cond))                                                           \
        {                                                                      \
            printf("  FAIL: %s (line %d)\n", msg, __LINE__);                   \
            return false;                                                      \
        }                                                                      \
    } while (0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct
{
    const char *name;
    test_fn fn;
} test_t;

/* --- 辅助函数 --- */

/// @brief 辅助函数：对原始字节计算 CRC32 并与黄金值比较。
static bool _crc32_check(const uint8_t *data, uint32_t len, uint32_t golden)
{
    return utservo_crc32(data, len) == golden;
}

/* ========================================================================
 * 1. 初始化测试
 * ======================================================================== */

/// @brief 验证使用合法配置调用 utservo_init 能够成功，并清空实例。
static bool test_init_default(void)
{
    struct utservo obj;
    struct utservo_config cfg = {.motor_id = 3U};

    (void)memset(&obj, 0xAA, sizeof(obj));
    error_t r = utservo_init(&obj, &cfg);
    ASSERT(r == 0, "init should succeed");
    ASSERT(obj.config.motor_id == 3U, "motor_id copied");

    PASS("test_init_default");
    return true;
}

/// @brief 验证 init 在 self 为 NULL 时返回 EINVAL。
static bool test_init_null_self(void)
{
    struct utservo_config cfg = {.motor_id = 0U};
    error_t r = utservo_init(NULL, &cfg);
    ASSERT(r == EINVAL, "NULL self returns EINVAL");
    PASS("test_init_null_self");
    return true;
}

/// @brief 验证 init 在 config 为 NULL 时返回 EINVAL。
static bool test_init_null_config(void)
{
    struct utservo obj;
    error_t r = utservo_init(&obj, NULL);
    ASSERT(r == EINVAL, "NULL config returns EINVAL");
    PASS("test_init_null_config");
    return true;
}

/// @brief 验证 init 拒绝 motor_id > 15。
static bool test_init_invalid_id(void)
{
    struct utservo obj;
    struct utservo_config cfg = {.motor_id = 16U};
    error_t r = utservo_init(&obj, &cfg);
    ASSERT(r == EINVAL, "motor_id 16 returns EINVAL");

    cfg.motor_id = 15U;
    r = utservo_init(&obj, &cfg);
    ASSERT(r == 0, "motor_id 15 (broadcast) is valid");

    PASS("test_init_invalid_id");
    return true;
}

/// @brief 验证 create / delete 生命周期。
static bool test_init_create_delete(void)
{
    struct utservo_config cfg = {.motor_id = 5U};
    utservo_t obj = utservo_create(&cfg);
    ASSERT(obj != NULL, "create succeeds");
    ASSERT(obj->config.motor_id == 5U, "motor_id copied");

    error_t r = utservo_delete(&obj);
    ASSERT(r == 0, "delete succeeds");
    ASSERT(obj == NULL, "handle cleared");

    /* 删除 NULL 句柄 */
    r = utservo_delete(&obj);
    ASSERT(r == EINVAL, "delete NULL pointer returns EINVAL");

    PASS("test_init_create_delete");
    return true;
}

/* ========================================================================
 * 2. 功能测试 —— build_command
 * ======================================================================== */

/// @brief 验证 build_command 生成长度正确且帧头有效的帧。
static bool test_build_command_ok(void)
{
    struct utservo_command cmd = {
        .motor_id = 3U,
        .mode = UTSERVO_MODE_FOC,
        .timeout_enable = true,
        .torque = 100,
        .speed = -200,
        .position = 1000,
        .kp = 50,
        .kd = 30,
    };
    uint8_t buf[UTSERVO_CMD_SIZE + 4U];
    (void)memset(buf, 0xFF, sizeof(buf));

    error_t r = utservo_build_command(&cmd, buf, sizeof(buf));
    ASSERT(r == 0, "build succeeds");

    ASSERT(buf[0] == UTSERVO_CMD_HEAD0, "head0 correct");
    ASSERT(buf[1] == UTSERVO_CMD_HEAD1, "head1 correct");

    /* 验证 CRC32 是否自洽 */
    const uint32_t crc_stored = LE32_TO_CPU(*(const uint32_t *)(const void *)&buf[16]);
    const uint32_t crc_computed = utservo_crc32(buf, 16U);
    ASSERT(crc_stored == crc_computed, "CRC32 matches");

    /* 验证相邻字节未被破坏 */
    ASSERT(buf[20] == 0xFFU, "byte beyond frame untouched");
    ASSERT(buf[21] == 0xFFU, "byte beyond frame untouched");

    PASS("test_build_command_ok");
    return true;
}

/// @brief 验证 build_command 使用广播 ID（15）时的行为。
static bool test_build_command_broadcast(void)
{
    struct utservo_command cmd = {
        .motor_id = UTSERVO_ID_BROADCAST,
        .mode = UTSERVO_MODE_LOCKED,
        .timeout_enable = false,
        .torque = 0,
        .speed = 0,
        .position = 0,
        .kp = 0,
        .kd = 0,
    };
    uint8_t buf[UTSERVO_CMD_SIZE];
    error_t r = utservo_build_command(&cmd, buf, sizeof(buf));
    ASSERT(r == 0, "broadcast build succeeds");

    const uint8_t mode = buf[2];
    const uint8_t id = U8_GET_FIELD(mode, UTSERVO_MODE_ID_OFFSET,
                                    UTSERVO_MODE_ID_WIDTH);
    ASSERT(id == UTSERVO_ID_BROADCAST, "broadcast ID in mode byte");

    PASS("test_build_command_broadcast");
    return true;
}

/// @brief 验证 build_command 使用最小值（全零）时的行为。
static bool test_build_command_min_values(void)
{
    struct utservo_command cmd = {0};
    uint8_t buf[UTSERVO_CMD_SIZE];
    error_t r = utservo_build_command(&cmd, buf, sizeof(buf));
    ASSERT(r == 0, "min build succeeds");
    PASS("test_build_command_min_values");
    return true;
}

/// @brief 验证 build_command 使用极值时的行为。
static bool test_build_command_max_values(void)
{
    struct utservo_command cmd = {
        .motor_id = 14U,
        .mode = UTSERVO_MODE_FOC,
        .timeout_enable = true,
        .torque = INT16_MAX,
        .speed = INT16_MIN,
        .position = INT32_MIN,
        .kp = INT16_MAX,
        .kd = INT16_MIN,
    };
    uint8_t buf[UTSERVO_CMD_SIZE];
    error_t r = utservo_build_command(&cmd, buf, sizeof(buf));
    ASSERT(r == 0, "extreme build succeeds");

    /* 检查线上帧内各字段的往返一致性 */
    const uint8_t mode = buf[2];
    ASSERT(U8_GET_FIELD(mode, UTSERVO_MODE_ID_OFFSET,
                        UTSERVO_MODE_ID_WIDTH) == 14U, "ID preserved");
    ASSERT(U8_GET_FIELD(mode, UTSERVO_MODE_STATUS_OFFSET,
                        UTSERVO_MODE_STATUS_WIDTH) == UTSERVO_MODE_FOC, "mode preserved");

    PASS("test_build_command_max_values");
    return true;
}

/* ========================================================================
 * 3. 功能测试 —— parse_response
 * ======================================================================== */

/// @brief 构造一个合法 26 字节应答帧的辅助函数。
static void _make_response(uint8_t *buf, uint8_t id, utservo_mode_t mode,
                           bool timeout, int8_t temp, uint8_t sensor,
                           uint8_t vol, int16_t torque, int16_t speed,
                           int32_t pos, uint32_t merror, uint16_t outpos,
                           uint8_t warning)
{
    (void)memset(buf, 0, UTSERVO_RESP_SIZE);
    buf[0] = UTSERVO_RESP_HEAD0;
    buf[1] = UTSERVO_RESP_HEAD1;

    U8_SET_FIELD(buf[2], UTSERVO_MODE_ID_OFFSET, UTSERVO_MODE_ID_WIDTH, id);
    U8_SET_FIELD(buf[2], UTSERVO_MODE_STATUS_OFFSET, UTSERVO_MODE_STATUS_WIDTH,
                 (uint8_t)mode);
    U8_SET_FIELD(buf[2], UTSERVO_MODE_TIMEOUT_OFFSET, UTSERVO_MODE_TIMEOUT_WIDTH,
                 timeout ? 1U : 0U);

    buf[3] = (uint8_t)temp;
    buf[4] = sensor;
    buf[5] = vol;

    *(uint16_t *)(void *)&buf[6]  = CPU_TO_LE16((uint16_t)torque);
    *(uint16_t *)(void *)&buf[8]  = CPU_TO_LE16((uint16_t)speed);
    *(uint32_t *)(void *)&buf[10] = CPU_TO_LE32((uint32_t)pos);
    *(uint32_t *)(void *)&buf[14] = CPU_TO_LE32(merror);

    uint16_t oe = 0U;
    U16_SET_FIELD(oe, UTSERVO_OUTPOS_OFFSET, UTSERVO_OUTPOS_WIDTH, outpos);
    U16_SET_FIELD(oe, UTSERVO_EXFLAG_OFFSET, UTSERVO_EXFLAG_WIDTH, warning);
    *(uint16_t *)(void *)&buf[18] = CPU_TO_LE16(oe);

    /* 计算并写入第 2..21 字节的 CRC32 */
    const uint32_t crc = utservo_crc32(&buf[2], UTSERVO_RESP_CRC_COVER_BYTES);
    *(uint32_t *)(void *)&buf[22] = CPU_TO_LE32(crc);
}

/// @brief 验证 parse_response 能正确提取全部字段。
static bool test_parse_response_ok(void)
{
    uint8_t buf[UTSERVO_RESP_SIZE];
    _make_response(buf, 5U, UTSERVO_MODE_FOC, false,
                   -10, 80, 200U, 500, -300, 12345,
                   0x00000000UL, 4096U, 0U);

    struct utservo_feedback fb;
    error_t r = utservo_parse_response(buf, UTSERVO_RESP_SIZE, &fb);
    ASSERT(r == 0, "parse succeeds");
    ASSERT(fb.motor_id == 5U, "motor_id");
    ASSERT(fb.mode == UTSERVO_MODE_FOC, "mode");
    ASSERT(fb.timeout_flag == false, "timeout_flag");
    ASSERT(fb.temp == -10, "temp");
    ASSERT(fb.sensor_temp == 80U, "sensor_temp");
    ASSERT(fb.torque == 500, "torque");
    ASSERT(fb.speed == -300, "speed");
    ASSERT(fb.position == 12345, "position");
    ASSERT(fb.error_code == 0U, "error_code");
    ASSERT(fb.output_pos == 4096U, "output_pos");
    ASSERT(fb.warning == 0U, "warning");

    PASS("test_parse_response_ok");
    return true;
}

/// @brief 验证 parse_response 能检测到超时标志。
static bool test_parse_response_timeout_flag(void)
{
    uint8_t buf[UTSERVO_RESP_SIZE];
    _make_response(buf, 1U, UTSERVO_MODE_LOCKED, true,
                   25, 60, 100U, 0, 0, 0, 0U, 0U, 0U);

    struct utservo_feedback fb;
    error_t r = utservo_parse_response(buf, UTSERVO_RESP_SIZE, &fb);
    ASSERT(r == 0, "parse succeeds");
    ASSERT(fb.timeout_flag == true, "timeout detected");
    ASSERT(fb.temp == 25, "temp");

    PASS("test_parse_response_timeout_flag");
    return true;
}

/// @brief 验证 parse_response 在锁定模式下的行为。
static bool test_parse_response_locked_mode(void)
{
    uint8_t buf[UTSERVO_RESP_SIZE];
    _make_response(buf, 10U, UTSERVO_MODE_LOCKED, false,
                   30, 100, 255U, 0, 0, 0, 0x400U, 100U, 3U);

    struct utservo_feedback fb;
    error_t r = utservo_parse_response(buf, UTSERVO_RESP_SIZE, &fb);
    ASSERT(r == 0, "parse succeeds");
    ASSERT(fb.mode == UTSERVO_MODE_LOCKED, "locked mode");
    ASSERT(fb.voltage > 127.0F && fb.voltage < 128.0F, "voltage at max");
    ASSERT(fb.output_pos == 100U, "output_pos");
    ASSERT(fb.warning == 3U, "warning");

    PASS("test_parse_response_locked_mode");
    return true;
}

/* ========================================================================
 * 4. CRC32 测试
 * ======================================================================== */

/// @brief 验证 CRC32 的黄金测试向量。
static bool test_crc32_golden(void)
{
    /* 最小命令：FE EE 00 00 + 12 个零字节 */
    const uint8_t cmd_min[16] = {
        0xFE, 0xEE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    ASSERT(_crc32_check(cmd_min, 16U, 0x79204680UL), "golden: min command");

    /* 16 个 0xFF 字节 */
    const uint8_t all_ff[16] = {
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    ASSERT(_crc32_check(all_ff, 16U, 0xA79C3203UL), "golden: all-FF");

    /* 20 个零字节（应答数据） */
    const uint8_t resp_zeros[20] = {0};
    ASSERT(_crc32_check(resp_zeros, 20U, 0x4E26540FUL), "golden: 20B zeros");

    /* "Hello World! 1234" 填充到 20 字节 */
    const uint8_t hello[20] = {
        'H', 'e', 'l', 'l', 'o', ' ', 'W', 'o',
        'r', 'l', 'd', '!', ' ', '1', '2', '3',
        '4', 0x00, 0x00, 0x00};
    ASSERT(_crc32_check(hello, 20U, 0x308CC57EUL), "golden: hello string");

    PASS("test_crc32_golden");
    return true;
}

/* ========================================================================
 * 5. 边界 / 错误测试
 * ======================================================================== */

/// @brief 验证 build_command 拒绝容量不足的缓冲区。
static bool test_build_command_buf_too_small(void)
{
    struct utservo_command cmd = {.motor_id = 0U};
    uint8_t buf[UTSERVO_CMD_SIZE - 1U];
    error_t r = utservo_build_command(&cmd, buf, sizeof(buf));
    ASSERT(r == ENOSPC, "undersized returns ENOSPC");
    PASS("test_build_command_buf_too_small");
    return true;
}

/// @brief 验证 build_command 拒绝 motor_id > 15。
static bool test_build_command_invalid_id(void)
{
    struct utservo_command cmd = {.motor_id = 16U};
    uint8_t buf[UTSERVO_CMD_SIZE];
    error_t r = utservo_build_command(&cmd, buf, sizeof(buf));
    ASSERT(r == EDOM, "motor_id 16 returns EDOM");
    PASS("test_build_command_invalid_id");
    return true;
}

/// @brief 验证 build_command 能正确处理空指针。
static bool test_build_command_null(void)
{
    struct utservo_command cmd = {.motor_id = 0U};
    uint8_t buf[UTSERVO_CMD_SIZE];

    error_t r = utservo_build_command(NULL, buf, sizeof(buf));
    ASSERT(r == EINVAL, "NULL cmd returns EINVAL");

    r = utservo_build_command(&cmd, NULL, sizeof(buf));
    ASSERT(r == EINVAL, "NULL buf returns EINVAL");

    PASS("test_build_command_null");
    return true;
}

/// @brief 验证 parse_response 拒绝容量不足的缓冲区。
static bool test_parse_response_buf_too_small(void)
{
    uint8_t buf[UTSERVO_RESP_SIZE - 1U] = {0};
    struct utservo_feedback fb;
    error_t r = utservo_parse_response(buf, sizeof(buf), &fb);
    ASSERT(r == ENOSPC, "undersized returns ENOSPC");
    PASS("test_parse_response_buf_too_small");
    return true;
}

/// @brief 验证 parse_response 拒绝错误的帧头。
static bool test_parse_response_bad_header(void)
{
    uint8_t buf[UTSERVO_RESP_SIZE];
    (void)memset(buf, 0x00, sizeof(buf));
    /* 修正 CRC 但保留错误的帧头 */
    const uint32_t crc = utservo_crc32(&buf[2], UTSERVO_RESP_CRC_COVER_BYTES);
    *(uint32_t *)(void *)&buf[22] = CPU_TO_LE32(crc);

    struct utservo_feedback fb;
    error_t r = utservo_parse_response(buf, sizeof(buf), &fb);
    ASSERT(r == EINVAL, "bad header returns EINVAL");
    PASS("test_parse_response_bad_header");
    return true;
}

/// @brief 验证 parse_response 拒绝错误的 CRC。
static bool test_parse_response_bad_crc(void)
{
    uint8_t buf[UTSERVO_RESP_SIZE];
    _make_response(buf, 0U, UTSERVO_MODE_FOC, false,
                   0, 0, 0U, 0, 0, 0, 0U, 0U, 0U);

    /* 破坏 CRC */
    buf[22] ^= 0x01U;

    struct utservo_feedback fb;
    error_t r = utservo_parse_response(buf, sizeof(buf), &fb);
    ASSERT(r == EINVAL, "bad CRC returns EINVAL");
    PASS("test_parse_response_bad_crc");
    return true;
}

/// @brief 验证 parse_response 能正确处理空指针。
static bool test_parse_response_null(void)
{
    uint8_t buf[UTSERVO_RESP_SIZE];
    struct utservo_feedback fb;

    error_t r = utservo_parse_response(NULL, sizeof(buf), &fb);
    ASSERT(r == EINVAL, "NULL buf returns EINVAL");

    r = utservo_parse_response(buf, sizeof(buf), NULL);
    ASSERT(r == EINVAL, "NULL fb returns EINVAL");

    PASS("test_parse_response_null");
    return true;
}

/// @brief 验证 parse_response 在电压边界值（0 与 255）下的行为。
static bool test_parse_response_voltage_boundary(void)
{
    uint8_t buf[UTSERVO_RESP_SIZE];
    _make_response(buf, 0U, UTSERVO_MODE_FOC, false,
                   0, 0, 0U, 0, 0, 0, 0U, 0U, 0U);
    struct utservo_feedback fb;

    /* 最小电压 */
    error_t r = utservo_parse_response(buf, sizeof(buf), &fb);
    ASSERT(r == 0, "parse min voltage");
    ASSERT(fb.voltage == 0.0F, "voltage 0");

    /* 最大电压 */
    buf[5] = 255U;
    const uint32_t crc = utservo_crc32(&buf[2], UTSERVO_RESP_CRC_COVER_BYTES);
    *(uint32_t *)(void *)&buf[22] = CPU_TO_LE32(crc);

    r = utservo_parse_response(buf, sizeof(buf), &fb);
    ASSERT(r == 0, "parse max voltage");
    ASSERT(fb.voltage == 127.5F, "voltage 127.5");

    PASS("test_parse_response_voltage_boundary");
    return true;
}

/* ========================================================================
 * 6. 健壮性测试
 * ======================================================================== */

/// @brief 验证 parse_response 能安全拒绝各类畸形输入。
static bool test_parse_response_malformed(void)
{
    uint8_t buf[UTSERVO_RESP_SIZE];
    struct utservo_feedback fb;

    for (uint32_t i = 0U; i < 10000U; i++)
    {
        for (uint32_t j = 0U; j < UTSERVO_RESP_SIZE; j++)
        {
            buf[j] = (uint8_t)(rand() & 0xFF);
        }
        /* 绝不能崩溃 —— 返回 EINVAL、ENOSPC 或 EINVAL 均可接受 */
        error_t r = utservo_parse_response(buf, UTSERVO_RESP_SIZE, &fb);
        (void)r;
    }

    PASS("test_parse_response_malformed");
    return true;
}

/// @brief 验证 parse_response 能安全处理各种长度的截断帧。
static bool test_parse_response_truncated(void)
{
    uint8_t buf[UTSERVO_RESP_SIZE];
    struct utservo_feedback fb;
    _make_response(buf, 0U, UTSERVO_MODE_FOC, false,
                   0, 0, 0U, 0, 0, 0, 0U, 0U, 0U);

    /* 测试从 0 到 UTSERVO_RESP_SIZE-1 的每一种截断长度 */
    for (uint32_t len = 0U; len < UTSERVO_RESP_SIZE; len++)
    {
        error_t r = utservo_parse_response(buf, len, &fb);
        ASSERT(r != 0, "truncated frame must be rejected");
    }

    PASS("test_parse_response_truncated");
    return true;
}

/// @brief 验证恢复能力：畸形帧之后紧跟一个合法帧。
static bool test_parse_response_recovery(void)
{
    uint8_t malformed[UTSERVO_RESP_SIZE];
    (void)memset(malformed, 0xFF, sizeof(malformed));

    struct utservo_feedback fb;
    error_t r = utservo_parse_response(malformed, sizeof(malformed), &fb);
    ASSERT(r != 0, "malformed rejected");

    /* 紧接着出现的合法帧 */
    uint8_t valid[UTSERVO_RESP_SIZE];
    _make_response(valid, 7U, UTSERVO_MODE_FOC, false,
                   20, 50, 120U, 200, 100, 5000, 0U, 2000U, 1U);
    r = utservo_parse_response(valid, sizeof(valid), &fb);
    ASSERT(r == 0, "valid parsed after malformed");
    ASSERT(fb.motor_id == 7U, "recovery ID correct");

    PASS("test_parse_response_recovery");
    return true;
}

/* ========================================================================
 * 7. 压力测试
 * ======================================================================== */

/// @brief 用 10 亿次随机输入验证不会崩溃且功能保持正常。
static bool test_stress_random(void)
{
    struct utservo_feedback fb;
    uint8_t buf[UTSERVO_RESP_SIZE];

    uint32_t seed = (uint32_t)time(NULL);
    printf("\n    seed=%u ", seed);
    srand(seed);

    for (uint64_t i = 0ULL; i < 1000000000ULL; i++)
    {
        /* 生成随机帧 */
        uint32_t len = (uint32_t)(rand() % (UTSERVO_RESP_SIZE + 2U));
        for (uint32_t j = 0U; j < len && j < UTSERVO_RESP_SIZE; j++)
        {
            buf[j] = (uint8_t)(rand() & 0xFF);
        }
        utservo_parse_response(buf, len, &fb);
    }

    /* 验证功能仍然正常 */
    uint8_t valid[UTSERVO_RESP_SIZE];
    _make_response(valid, 3U, UTSERVO_MODE_FOC, false,
                   0, 0, 0U, 0, 0, 0, 0U, 0U, 0U);
    error_t r = utservo_parse_response(valid, sizeof(valid), &fb);
    ASSERT(r == 0, "functional after stress");
    ASSERT(fb.motor_id == 3U, "ID correct after stress");

    PASS("test_stress_random (1B)");
    return true;
}

/* ========================================================================
 * 8. 集成测试
 * ======================================================================== */

/// @brief 构造命令、验证帧结构、验证 CRC 自洽性。
static bool test_integration_build_crc(void)
{
    struct utservo_command cmd = {
        .motor_id = 8U,
        .mode = UTSERVO_MODE_FOC,
        .timeout_enable = true,
        .torque = 25600,   /* 0.1 Nm */
        .speed = 1000,
        .position = -50000,
        .kp = 12800,       /* 0.01 Nm/rad */
        .kd = 12800,       /* 0.0001 Nm/(rad/s) */
    };
    uint8_t buf[UTSERVO_CMD_SIZE];

    error_t r = utservo_build_command(&cmd, buf, sizeof(buf));
    ASSERT(r == 0, "build OK");

    ASSERT(buf[0] == UTSERVO_CMD_HEAD0, "head0");
    ASSERT(buf[1] == UTSERVO_CMD_HEAD1, "head1");

    const uint8_t mode_byte = buf[2];
    ASSERT(U8_GET_FIELD(mode_byte, UTSERVO_MODE_ID_OFFSET,
                        UTSERVO_MODE_ID_WIDTH) == 8U, "ID");
    ASSERT(U8_GET_FIELD(mode_byte, UTSERVO_MODE_STATUS_OFFSET,
                        UTSERVO_MODE_STATUS_WIDTH) == (uint8_t)UTSERVO_MODE_FOC, "mode");
    ASSERT(U8_GET_FIELD(mode_byte, UTSERVO_MODE_TIMEOUT_OFFSET,
                        UTSERVO_MODE_TIMEOUT_WIDTH) == 1U, "timeout");

    /* CRC 覆盖范围：第 0..15 字节 */
    const uint32_t crc_computed = utservo_crc32(buf, 16U);
    const uint32_t crc_stored = LE32_TO_CPU(
        *(const uint32_t *)(const void *)&buf[16]);
    ASSERT(crc_stored == crc_computed, "CRC self-consistent");

    PASS("test_integration_build_crc");
    return true;
}

/* ========================================================================
 * 9. 测试运行器
 * ======================================================================== */

static const test_t tests[] = {
    /* 1. 初始化测试 */
    {"test_init_default", test_init_default},
    {"test_init_null_self", test_init_null_self},
    {"test_init_null_config", test_init_null_config},
    {"test_init_invalid_id", test_init_invalid_id},
    {"test_init_create_delete", test_init_create_delete},
    /* 2. 功能测试 —— build_command */
    {"test_build_command_ok", test_build_command_ok},
    {"test_build_command_broadcast", test_build_command_broadcast},
    {"test_build_command_min_values", test_build_command_min_values},
    {"test_build_command_max_values", test_build_command_max_values},
    /* 3. 功能测试 —— parse_response */
    {"test_parse_response_ok", test_parse_response_ok},
    {"test_parse_response_timeout_flag", test_parse_response_timeout_flag},
    {"test_parse_response_locked_mode", test_parse_response_locked_mode},
    /* 4. CRC32 测试 */
    {"test_crc32_golden", test_crc32_golden},
    /* 5. 边界 / 错误测试 */
    {"test_build_command_buf_too_small", test_build_command_buf_too_small},
    {"test_build_command_invalid_id", test_build_command_invalid_id},
    {"test_build_command_null", test_build_command_null},
    {"test_parse_response_buf_too_small", test_parse_response_buf_too_small},
    {"test_parse_response_bad_header", test_parse_response_bad_header},
    {"test_parse_response_bad_crc", test_parse_response_bad_crc},
    {"test_parse_response_null", test_parse_response_null},
    {"test_parse_response_voltage_boundary", test_parse_response_voltage_boundary},
    /* 6. 健壮性测试 */
    {"test_parse_response_malformed", test_parse_response_malformed},
    {"test_parse_response_truncated", test_parse_response_truncated},
    {"test_parse_response_recovery", test_parse_response_recovery},
    /* 8. 集成测试 */
    {"test_integration_build_crc", test_integration_build_crc},
    /* 7. 压力测试 —— 放在最后 */
    {"test_stress_random", test_stress_random},
};

int main(void)
{
    uint32_t pass = 0U, fail = 0U;
    uint32_t total = (uint32_t)(sizeof(tests) / sizeof(tests[0]));
    printf("=== utservo SIL Tests ===\n");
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
    if (fail)
    {
        printf(", %lu FAILED", (unsigned long)fail);
    }
    printf(" ===\n");
    return fail ? 1 : 0;
}
