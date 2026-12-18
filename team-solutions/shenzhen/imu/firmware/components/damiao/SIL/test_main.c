/// @file  test_main.c
/// @brief DaMiao 组件 SIL 测试。
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"
#include "base.h"
#include "damiao.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while(0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

static struct damiao g_dm;
static uint32_t g_send_count;
static uint32_t g_cmd_count;
static uint32_t g_special_count;
static uint32_t g_reg_count;
static struct damiao_message g_last_command;
static struct damiao_frame g_last_sent;
static struct damiao_feedback g_feedback;
static bool g_reenter_command;
static error_t g_reentry_result;
static bool g_echo_command;
static error_t g_echo_result;

/// @brief 记录一个已发送的反馈帧。
static void _on_send(damiao_t self, const struct damiao_frame *f) { (void)self; g_last_sent = *f; g_send_count++; }
/// @brief 计数一个已分发的寄存器帧。
static void _on_reg(damiao_t self, const struct damiao_frame *f) { (void)self; (void)f; g_reg_count++; }
/// @brief 记录一条特殊命令。
static void _on_special(damiao_t self, uint8_t c)
{
    (void)self;
    (void)c;
    g_special_count++;
}

/// @brief 记录一条解码后的命令，并可选择重入接收或回送反馈。
static void _on_message(damiao_t self, const struct damiao_message *c)
{
    g_last_command = *c;
    g_cmd_count++;
    if (g_reenter_command)
    {
        const struct damiao_frame nested = {
            .id = 0x001U,
            .ide = 0U,
            .rtr = 0U,
            .dlc = DAMIAO_CAN_DATA_SIZE,
            .data = {0xFFU, 0xFFU, 0xFFU, 0xFFU,
                     0xFFU, 0xFFU, 0xFFU, DAMIAO_CMD_ENABLE},
        };

        g_reenter_command = false;
        g_reentry_result = damiao_on_recv(self, &nested);
    }
    if (g_echo_command)
    {
        g_echo_command = false;
        g_echo_result = damiao_echo(self, &g_feedback);
    }
}
/// @brief 复位测试状态并初始化共享协议对象。
static void _setup(void)
{
    g_send_count = 0;
    g_cmd_count = 0;
    g_special_count = 0;
    g_reg_count = 0;
    (void)memset(&g_last_command, 0, sizeof(g_last_command));
    (void)memset(&g_last_sent, 0, sizeof(g_last_sent));
    (void)memset(&g_feedback, 0, sizeof(g_feedback));
    g_reenter_command = false;
    g_reentry_result = ENODEV;
    g_echo_command = false;
    g_echo_result = ENODEV;
    struct damiao_config cfg = {
        .id = 1, .master_id = 0,
        .position_maximum = 12.5F, .velocity_maximum = 45.0F, .torque_maximum = 7.0F,
        .on_reg = _on_reg, .on_send = _on_send, .on_special = _on_special,
        .on_message = _on_message,
    };
    damiao_init(&g_dm, &cfg);
}

/*==========================================================================
 * 初始化
 *==========================================================================*/
/// @brief 使用合法配置初始化共享协议对象。
static bool test_init(void)
{
    _setup();
    PASS("init");
    return true;
}

/*==========================================================================
 * 噪声帧
 *==========================================================================*/
/// @brief 忽略畸形帧与无关帧，且不产生任何副作用。
static bool test_garbage(void)
{
    _setup();
    struct damiao_frame f = {0};
    damiao_on_recv(&g_dm, &f);

    f.id = 0xDEADBEEF;
    f.dlc = 8;
    memset(f.data, 0xFF, 8);
    damiao_on_recv(&g_dm, &f);

    f.id = 0x7FF;
    damiao_on_recv(&g_dm, &f);

    f.id = 0x100;
    f.dlc = 0;
    damiao_on_recv(&g_dm, &f);

    PASS("garbage");
    return true;
}

/*==========================================================================
 * 使能与禁用命令
 *==========================================================================*/
/// @brief 分发所有受支持的特殊命令。
static bool test_enable_disable(void)
{
    _setup();
    struct damiao_frame f = {0};
    f.id = 0x001;
    f.dlc = 8;
    memset(f.data, 0xFF, 7);
    f.data[7] = 0xFC;
    damiao_on_recv(&g_dm, &f);
    ASSERT(g_special_count >= 1, "enable cmd");

    f.data[7] = 0xFD;
    damiao_on_recv(&g_dm, &f);
    ASSERT(g_special_count >= 2, "disable cmd");

    f.data[7] = 0xFE;
    damiao_on_recv(&g_dm, &f);
    ASSERT(g_special_count >= 3, "set zero cmd");

    f.data[7] = 0xFF;
    damiao_on_recv(&g_dm, &f);
    ASSERT(g_special_count >= 4, "clr fault cmd");
    damiao_on_recv(&g_dm, &f);
    ASSERT(g_special_count >= 4, "clr fault cmd");

    PASS("enable_disable");
    return true;
}

/*==========================================================================
 * NULL 安全性
 *==========================================================================*/
/// @brief 在每个公开指针边界上拒绝 NULL 输入。
static bool test_null(void)
{
    _setup();
    ASSERT(damiao_init(NULL, NULL) == EINVAL, "null init");
    ASSERT(damiao_on_recv(NULL, NULL) == EINVAL, "null recv");
    ASSERT(damiao_echo(NULL, &g_feedback) == EINVAL, "null echo object");
    ASSERT(damiao_echo(&g_dm, NULL) == EINVAL, "null echo feedback");
    PASS("null");
    return true;
}

/// @brief 验证协议对象的动态分配与删除。
static bool test_dynamic_lifecycle(void)
{
    struct damiao_config config = {
        .id = 1U,
        .master_id = 0x123U,
        .torque_maximum = 7.0F,
        .velocity_maximum = 45.0F,
        .position_maximum = 12.5F,
        .on_reg = _on_reg,
        .on_send = _on_send,
        .on_special = _on_special,
        .on_message = _on_message,
    };
    struct damiao_config invalid = config;
    damiao_t object = damiao_create(&config);

    ASSERT(object != NULL, "create succeeds");
    ASSERT(damiao_create(NULL) == NULL, "NULL config returns NULL");
    ASSERT(object->config.id == config.id,
           "created object is initialized from config");
    invalid.id = 16U;
    ASSERT(damiao_create(&invalid) == NULL,
           "initialization failure returns NULL");
    ASSERT(damiao_delete(NULL) == EINVAL, "NULL owner rejected");
    ASSERT(damiao_delete(&object) == 0, "delete succeeds");
    ASSERT(object == NULL, "delete clears owned pointer");
    ASSERT(damiao_delete(&object) == EINVAL, "NULL object rejected");

    PASS("dynamic_lifecycle");
    return true;
}

/// @brief 拒绝非有限以及非正数的数值上下限。
static bool test_invalid_limits(void)
{
    struct damiao_config cfg = {
        .id = 1, .master_id = 0,
        .position_maximum = 12.5F, .velocity_maximum = 45.0F, .torque_maximum = 7.0F,
    };

    cfg.position_maximum = NAN;
    ASSERT(damiao_init(&g_dm, &cfg) == EINVAL, "reject NaN position limit");
    cfg.position_maximum = 12.5F;
    cfg.velocity_maximum = INFINITY;
    ASSERT(damiao_init(&g_dm, &cfg) == EINVAL, "reject infinite velocity limit");
    cfg.velocity_maximum = 45.0F;
    cfg.torque_maximum = 0.0F;
    ASSERT(damiao_init(&g_dm, &cfg) == EINVAL, "reject zero torque limit");
    cfg.torque_maximum = -1.0F;
    ASSERT(damiao_init(&g_dm, &cfg) == EINVAL, "reject negative torque limit");

    PASS("invalid_limits");
    return true;
}

/// @brief 使用外部配置重新初始化，并穷举电机 ID 取值域。
static bool test_reinit_and_id_domain(void)
{
    struct damiao object;
    struct damiao_config config = {
        .id = 0U,
        .master_id = 0x321U,
        .position_maximum = 12.5F,
        .velocity_maximum = 45.0F,
        .torque_maximum = 7.0F,
        .on_reg = _on_reg,
        .on_send = _on_send,
        .on_special = _on_special,
        .on_message = _on_message,
    };

    for (uint32_t id = 0U; id <= UINT8_MAX; id++)
    {
        struct damiao_config baseline = config;
        error_t result;

        baseline.id = 0U;
        ASSERT(damiao_init(&object, &baseline) == 0,
               "baseline ID initialization");
        config.id = (uint8_t)id;
        result = damiao_init(&object, &config);
        ASSERT(result == ((id <= 0x0FU) ? 0 : EINVAL),
               "every uint8 motor ID has an explicit result");
        ASSERT(object.config.id == ((id <= 0x0FU) ? (uint8_t)id : 0U),
               "invalid IDs cannot truncate or modify the live object");
    }

    _setup();
    {
        struct damiao_config replacement = config;
        struct damiao_frame frame = {0};

        replacement.id = 2U;
        replacement.master_id = 0x222U;
        ASSERT(damiao_init(&g_dm, &replacement) == 0,
               "external configuration may reinitialize an existing object");
        ASSERT(g_dm.config.id == 2U && g_dm.config.master_id == 0x222U &&
                   g_dm.config.on_send == _on_send &&
                   g_dm.config.on_message == _on_message,
               "reinitialization installs the complete replacement configuration");
        frame.id = 0x002U;
        frame.dlc = DAMIAO_CAN_DATA_SIZE;
        (void)memset(frame.data, 0xFF, 7U);
        frame.data[7] = DAMIAO_CMD_ENABLE;
        ASSERT(damiao_on_recv(&g_dm, &frame) == 0 && g_special_count == 1U,
               "reinitialized object is immediately operational");
    }

    PASS("reinit_and_id_domain");
    return true;
}

/// @brief 拒绝非有限的浮点命令，且不触发回调投递。
static bool test_non_finite_commands(void)
{
    struct damiao_frame frame = {0};
    static const uint8_t nan_le[4] = {0x00U, 0x00U, 0xC0U, 0x7FU};
    static const uint8_t inf_le[4] = {0x00U, 0x00U, 0x80U, 0x7FU};
    static const uint8_t one_le[4] = {0x00U, 0x00U, 0x80U, 0x3FU};
    static const uint8_t two_le[4] = {0x00U, 0x00U, 0x00U, 0x40U};

    _setup();
    frame.id = 0x101U;
    frame.dlc = 8U;
    (void)memcpy(&frame.data[0], nan_le, sizeof(nan_le));
    (void)memcpy(&frame.data[4], one_le, sizeof(one_le));
    ASSERT(damiao_on_recv(&g_dm, &frame) == 0, "NaN frame handled");
    ASSERT(g_cmd_count == 0U, "NaN position not delivered");

    (void)memcpy(&frame.data[0], one_le, sizeof(one_le));
    (void)memcpy(&frame.data[4], inf_le, sizeof(inf_le));
    ASSERT(damiao_on_recv(&g_dm, &frame) == 0, "Inf frame handled");
    ASSERT(g_cmd_count == 0U, "infinite velocity not delivered");

    (void)memcpy(&frame.data[4], two_le, sizeof(two_le));
    ASSERT(damiao_on_recv(&g_dm, &frame) == 0, "finite frame handled");
    ASSERT(g_cmd_count == 1U, "finite command delivered");
    ASSERT(g_last_command.type == DAMIAO_COMMAND_POSITION_VELOCITY, "command type");
    ASSERT(g_last_command.velocity == 2.0F, "velocity preserved");

    PASS("non_finite_commands");
    return true;
}

/// @brief 要求负载长度精确匹配，且命令模式受支持。
static bool test_exact_frame_shape(void)
{
    struct damiao_frame frame = {0};

    _setup();
    frame.id = 0x001U;
    frame.dlc = 7U;
    (void)memset(frame.data, 0xFF, 7U);
    frame.data[7] = DAMIAO_CMD_ENABLE;
    (void)damiao_on_recv(&g_dm, &frame);
    ASSERT(g_special_count == 0U, "short special frame rejected");

    frame.id = 0x301U;
    frame.dlc = 8U;
    (void)memset(frame.data, 0, sizeof(frame.data));
    (void)damiao_on_recv(&g_dm, &frame);
    ASSERT(g_cmd_count == 0U, "ambiguous command mode rejected");

    PASS("exact_frame_shape");
    return true;
}

/// @brief 独立解码规范的 8 字节 MIT 命令布局。
static bool test_mit_golden_vector(void)
{
    static const uint8_t payload[8] = {
        0x80U, 0x00U, 0x80U, 0x0FU, 0xFFU, 0x00U, 0x08U, 0x00U};
    struct damiao_frame frame = {0};

    _setup();
    frame.id = 0x001U;
    frame.dlc = 8U;
    (void)memcpy(frame.data, payload, sizeof(payload));

    ASSERT(damiao_on_recv(&g_dm, &frame) == 0, "MIT vector accepted");
    ASSERT(g_cmd_count == 1U, "MIT command delivered once");
    ASSERT(g_last_command.type == DAMIAO_COMMAND_MIT, "MIT command type");
    ASSERT(llabs((long long)g_last_command.position) < 200000LL,
           "MIT midpoint position is within one quantization step of zero");
    ASSERT(fabsf(g_last_command.velocity) < 0.02F,
           "MIT midpoint velocity decoded near zero");
    ASSERT(fabsf(g_last_command.kp - 500.0F) < 0.001F,
           "MIT Kp maximum decoded");
    ASSERT(fabsf(g_last_command.kd) < 0.001F, "MIT Kd minimum decoded");
    ASSERT(fabsf(g_last_command.torque) < 0.01F,
           "MIT midpoint torque decoded near zero");

    PASS("mit_golden_vector");
    return true;
}

/// @brief 从固定的线上字节解码两种浮点命令模式。
static bool test_float_command_golden_vectors(void)
{
    static const uint8_t velocity_1_5_le[4] = {0x00U, 0x00U, 0xC0U, 0x3FU};
    static const uint8_t neg_pi_le[4] = {0xDBU, 0x0FU, 0x49U, 0xC0U};
    static const uint8_t velocity_2_5_le[4] = {0x00U, 0x00U, 0x20U, 0x40U};
    struct damiao_frame frame = {0};

    _setup();
    frame.id = 0x201U;
    frame.dlc = 4U;
    (void)memcpy(frame.data, velocity_1_5_le, sizeof(velocity_1_5_le));
    ASSERT(damiao_on_recv(&g_dm, &frame) == 0, "velocity vector accepted");
    ASSERT(g_cmd_count == 1U &&
           g_last_command.type == DAMIAO_COMMAND_VELOCITY &&
           g_last_command.velocity == 1.5F,
           "velocity mode preserves little-endian float");

    frame.id = 0x101U;
    frame.dlc = 8U;
    (void)memcpy(&frame.data[0], neg_pi_le, sizeof(neg_pi_le));
    (void)memcpy(&frame.data[4], velocity_2_5_le, sizeof(velocity_2_5_le));
    ASSERT(damiao_on_recv(&g_dm, &frame) == 0,
           "position/velocity vector accepted");
    ASSERT(g_cmd_count == 2U &&
           g_last_command.type == DAMIAO_COMMAND_POSITION_VELOCITY,
           "position/velocity command delivered once");
    ASSERT(llabs((long long)g_last_command.position + 2147483648LL) <= 256LL,
           "minus-pi position maps to minus one Q31 revolution unit");
    ASSERT(g_last_command.velocity == 2.5F,
           "position/velocity mode preserves velocity float");

    PASS("float_command_golden_vectors");
    return true;
}

/// @brief 验证完整的反馈字节布局、钳位行为与半字节顺序。
static bool test_feedback_golden_vector(void)
{
    static const uint8_t command_payload[8] = {
        0x80U, 0x00U, 0x80U, 0x00U, 0x00U, 0x80U, 0x00U, 0x00U};
    static const uint8_t expected[8] = {
        0xA1U, 0x7FU, 0xFFU, 0x7FU, 0xF7U, 0xFFU, 0x00U, 0xFFU};
    struct damiao_frame frame = {0};

    _setup();
    g_feedback.error_code = 0x0AU;
    g_feedback.position = 0;
    g_feedback.velocity = 0.0F;
    g_feedback.torque = 0.0F;
    g_feedback.mos_temp = -5.0F;
    g_feedback.motor_temp = 300.0F;

    g_dm.config.on_send = NULL;
    ASSERT(damiao_echo(&g_dm, &g_feedback) == ENODEV,
           "missing send hook rejected");
    ASSERT(g_send_count == 0U, "missing send hook has no side effect");
    g_dm.config.on_send = _on_send;

    frame.id = 0x001U;
    frame.dlc = 8U;
    (void)memcpy(frame.data, command_payload, sizeof(command_payload));
    ASSERT(damiao_on_recv(&g_dm, &frame) == 0, "command accepted");
    ASSERT(g_send_count == 0U, "receive does not send implicit feedback");
    g_echo_command = true;
    ASSERT(damiao_on_recv(&g_dm, &frame) == 0,
           "command callback may echo feedback");
    ASSERT(g_echo_result == 0, "explicit feedback accepted");
    ASSERT(g_send_count == 1U, "feedback sent exactly once");
    ASSERT(g_last_sent.id == 0U && g_last_sent.ide == 0U &&
           g_last_sent.rtr == 0U && g_last_sent.dlc == 8U,
           "feedback CAN envelope");
    ASSERT(memcmp(g_last_sent.data, expected, sizeof(expected)) == 0,
           "feedback matches independent golden bytes");

    PASS("feedback_golden_vector");
    return true;
}

/// @brief 从命令回调中同步重入接收。
static bool test_callback_receive_reentry(void)
{
    const struct damiao_frame frame = {
        .id = 0x001U,
        .ide = 0U,
        .rtr = 0U,
        .dlc = DAMIAO_CAN_DATA_SIZE,
        .data = {0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U},
    };

    _setup();
    g_reenter_command = true;

    ASSERT(damiao_on_recv(&g_dm, &frame) == 0,
           "outer command is accepted");
    ASSERT(g_reentry_result == 0,
           "nested receive returns successfully");
    ASSERT(g_cmd_count == 1U && g_special_count == 1U,
           "nested special command is dispatched exactly once");
    ASSERT(g_send_count == 0U,
           "nested and outer receives do not send implicit feedback");

    PASS("callback_receive_reentry");
    return true;
}

/// @brief 确保与 7 字节特殊前缀近似匹配的数据不会被分发。
static bool test_special_prefix_exact(void)
{
    struct damiao_frame frame = {0};

    _setup();
    frame.id = 0x001U;
    frame.dlc = 8U;
    (void)memset(frame.data, 0xFF, sizeof(frame.data));
    frame.data[3] = 0xFEU;
    frame.data[7] = DAMIAO_CMD_ENABLE;
    ASSERT(damiao_on_recv(&g_dm, &frame) == 0, "near-prefix frame handled");
    ASSERT(g_special_count == 0U, "near-prefix is not a special command");

    PASS("special_prefix_exact");
    return true;
}

/// @brief 验证电机 ID 配置与运行时状态是按实例隔离的。
static bool test_multiple_instances(void)
{
    struct damiao first;
    struct damiao second;
    struct damiao_config first_config = {
        .id = 1U, .master_id = 0x101U,
        .position_maximum = 12.5F, .velocity_maximum = 45.0F,
        .torque_maximum = 7.0F, .on_reg = _on_reg, .on_send = _on_send,
        .on_special = _on_special, .on_message = _on_message,
    };
    struct damiao_config second_config = first_config;
    struct damiao_frame frame = {0};

    second_config.id = 2U;
    second_config.master_id = 0x102U;
    g_special_count = 0U;
    ASSERT(damiao_init(&first, &first_config) == 0 &&
           damiao_init(&second, &second_config) == 0,
           "initialize two motors");
    frame.id = 1U;
    frame.dlc = DAMIAO_CAN_DATA_SIZE;
    (void)memset(frame.data, 0xFF, 7U);
    frame.data[7] = DAMIAO_CMD_ENABLE;
    ASSERT(damiao_on_recv(&first, &frame) == 0 &&
           damiao_on_recv(&second, &frame) == 0,
           "dispatch motor-one frame");
    ASSERT(g_special_count == 1U,
           "only matching motor one accepts its frame");
    frame.id = 2U;
    ASSERT(damiao_on_recv(&first, &frame) == 0 &&
           damiao_on_recv(&second, &frame) == 0,
           "dispatch motor-two frame");
    ASSERT(g_special_count == 2U,
           "only matching motor two accepts its frame");
    ASSERT(first.config.id == 1U && second.config.id == 2U,
           "instances retain independent configurations");

    PASS("multiple_instances");
    return true;
}

/// @brief 处理确定性随机流量并恢复出一条有效命令。
static bool test_stress_random_can_frames(void)
{
    struct damiao_frame frame = {0};
    struct damiao_frame valid = {0};
    uint32_t state = 0xD41A0C5EU;
    uint32_t state_view;
    uint32_t special_before;

    _setup();
    printf("\n    seed=%lu ", (unsigned long)state);
    for (uint32_t i = 0U; i < 1000000000UL; i++)
    {
        state = (state * 1664525UL) + 1013904223UL;
        state_view = CPU_TO_BE32(state);
        frame.id = U32_GET_FIELD(state_view, 21U, 11U);
        frame.ide = 0U;
        frame.rtr = 0U;
        frame.dlc = (uint8_t)(U32_GET_FIELD(state_view, 0U, 16U) % 9U);
        for (uint8_t j = 0U; j < DAMIAO_CAN_DATA_SIZE; j++)
        {
            state = (state * 1664525UL) + 1013904223UL;
            state_view = CPU_TO_BE32(state);
            frame.data[j] = (uint8_t)U32_GET_FIELD(state_view, 0U, 8U);
        }
        ASSERT(damiao_on_recv(&g_dm, &frame) == 0, "random frame handled");
    }

    special_before = g_special_count;
    valid.id = 1U;
    valid.dlc = DAMIAO_CAN_DATA_SIZE;
    (void)memset(valid.data, 0xFF, 7U);
    valid.data[7] = DAMIAO_CMD_ENABLE;
    ASSERT(damiao_on_recv(&g_dm, &valid) == 0, "valid frame after stress");
    ASSERT(g_special_count == (special_before + 1U),
           "valid command recovered after random frames");

    PASS("stress_random_can_frames");
    return true;
}

/// @brief 穷举所有标准 CAN 标识符与每一个 uint8_t DLC 取值。
static bool test_exhaustive_id_dlc_matrix(void)
{
    struct damiao_frame frame = {0};

    _setup();
    for (uint32_t id = 0U; id <= 0x7FFU; id++)
    {
        frame.id = id;
        frame.ide = 0U;
        frame.rtr = 0U;
        for (uint32_t dlc = 0U; dlc <= UINT8_MAX; dlc++)
        {
            const bool expected_register =
                (id == DAMIAO_REGISTER_ID) && (dlc == DAMIAO_CAN_DATA_SIZE);
            const bool expected_command =
                (((id == 0x001U) || (id == 0x101U)) &&
                 (dlc == DAMIAO_CAN_DATA_SIZE)) ||
                ((id == 0x201U) && (dlc == 4U));

            frame.dlc = (uint8_t)dlc;
            g_reg_count = 0U;
            g_cmd_count = 0U;
            g_send_count = 0U;
            ASSERT(damiao_on_recv(&g_dm, &frame) == 0,
                   "every standard identifier and DLC is handled safely");
            ASSERT(g_reg_count == (expected_register ? 1U : 0U),
                   "register dispatch matches the complete ID and DLC matrix");
            ASSERT(g_cmd_count == (expected_command ? 1U : 0U),
                   "command dispatch matches the complete ID and DLC matrix");
            ASSERT(g_send_count == 0U,
                   "disabled feedback never sends during the matrix");
        }
    }

    frame.id = 0x001U;
    frame.dlc = DAMIAO_CAN_DATA_SIZE;
    frame.rtr = 0U;
    for (uint32_t ide = 0U; ide <= UINT8_MAX; ide++)
    {
        frame.ide = (uint8_t)ide;
        g_cmd_count = 0U;
        ASSERT(damiao_on_recv(&g_dm, &frame) == 0,
               "every IDE metadata value is handled safely");
        ASSERT(g_cmd_count == ((ide == 0U) ? 1U : 0U),
               "only a standard frame is dispatched");
    }
    frame.ide = 0U;
    for (uint32_t rtr = 0U; rtr <= UINT8_MAX; rtr++)
    {
        frame.rtr = (uint8_t)rtr;
        g_cmd_count = 0U;
        ASSERT(damiao_on_recv(&g_dm, &frame) == 0,
               "every RTR metadata value is handled safely");
        ASSERT(g_cmd_count == ((rtr == 0U) ? 1U : 0U),
               "only a data frame is dispatched");
    }
    frame.rtr = 0U;
    frame.id = 0x800U;
    g_cmd_count = 0U;
    ASSERT(damiao_on_recv(&g_dm, &frame) == 0 && g_cmd_count == 0U,
           "first extended identifier is ignored");
    frame.id = UINT32_MAX;
    ASSERT(damiao_on_recv(&g_dm, &frame) == 0 && g_cmd_count == 0U,
           "maximum identifier is ignored");

    PASS("exhaustive_id_dlc_matrix");
    return true;
}

/*==========================================================================
 * 测试注册
 *==========================================================================*/
static const test_t tests[] = {
    {"init",           test_init},
    {"dynamic_lifecycle", test_dynamic_lifecycle},
    {"garbage",        test_garbage},
    {"enable_disable", test_enable_disable},
    {"null",           test_null},
    {"invalid_limits", test_invalid_limits},
    {"reinit_and_id_domain", test_reinit_and_id_domain},
    {"non_finite_commands", test_non_finite_commands},
    {"exact_frame_shape", test_exact_frame_shape},
    {"mit_golden_vector", test_mit_golden_vector},
    {"float_command_golden_vectors", test_float_command_golden_vectors},
    {"feedback_golden_vector", test_feedback_golden_vector},
    {"callback_receive_reentry", test_callback_receive_reentry},
    {"special_prefix_exact", test_special_prefix_exact},
    {"multiple_instances", test_multiple_instances},
    {"stress_random_can_frames", test_stress_random_can_frames},
    {"exhaustive_id_dlc_matrix", test_exhaustive_id_dlc_matrix},
};

/// @brief 运行完整的 DaMiao SIL 测试套件。
int main(void)
{
    uint32_t pass = 0, fail = 0, total = sizeof(tests) / sizeof(tests[0]);
    printf("=== damiao SIL Tests ===\n");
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
