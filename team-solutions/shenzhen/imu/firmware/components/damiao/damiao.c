/// @file  damiao.c
/// @brief DaMiao CAN 电机协议实现。
#include "damiao.h"

#include "base.h"

#include <float.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define DAMIAO_PI 3.14159265358979323846F
#define DAMIAO_Q31_SCALE 2147483648.0F

/// @brief 标准 11 位 CAN 标识符布局：mode[10:8]、node[7:0]。
#define DAMIAO_ID_MODE(id) ((uint8_t)U16_GET_FIELD(                           \
    CPU_TO_BE16((uint16_t)(id)), 5U, 3U))
#define DAMIAO_ID_NODE(id) ((uint8_t)U16_GET_FIELD(                           \
    CPU_TO_BE16((uint16_t)(id)), 8U, 8U))

enum _damiao_id_mode
{
    DAMIAO_ID_MODE_MIT = 0U,
    DAMIAO_ID_MODE_POSITION_VELOCITY = 1U,
    DAMIAO_ID_MODE_VELOCITY = 2U,
};

#pragma pack(push, 1)

/// @brief MIT 负载字节布局：position[0:1]、velocity/Kp[2:4]、Kd/torque[5:7]。
struct _damiao_mit_payload
{
    uint16_t position;
    union
    {
        struct
        {
            uint16_t velocity;
            uint8_t velocity_tail;
        };
        struct
        {
            uint8_t kp_head;
            uint16_t kp;
        };
    };
    union
    {
        struct
        {
            uint16_t kd;
            uint8_t kd_tail;
        };
        struct
        {
            uint8_t torque_head;
            uint16_t torque;
        };
    };
};

/// @brief 特殊命令负载字节布局：prefix[0:6]、command[7]。
struct _damiao_special_payload
{
    uint8_t prefix[7];
    uint8_t command;
};

/// @brief 位置/速度负载，包含两个完整的小端 float。
struct _damiao_position_velocity_payload
{
    uint32_t position_le;
    uint32_t velocity_le;
};

/// @brief 速度负载，包含一个完整的小端 float。
struct _damiao_velocity_payload
{
    uint32_t velocity_le;
};

/// @brief 反馈字节布局：status[0]、position[1:2]、motion[3:5]、temperatures[6:7]。
struct _damiao_feedback_payload
{
    uint8_t status;
    uint16_t position;
    union
    {
        struct
        {
            uint16_t velocity;
            uint8_t velocity_tail;
        };
        struct
        {
            uint8_t torque_head;
            uint16_t torque;
        };
    };
    uint8_t mos_temp;
    uint8_t motor_temp;
};

#pragma pack(pop)

union _damiao_payload
{
    _Alignas(uint32_t) uint8_t bytes[DAMIAO_CAN_DATA_SIZE];
    struct _damiao_mit_payload mit;
    struct _damiao_special_payload special;
    struct _damiao_position_velocity_payload position_velocity;
    struct _damiao_velocity_payload velocity;
    struct _damiao_feedback_payload feedback;
};

_Static_assert(sizeof(float) == sizeof(uint32_t),
               "DaMiao float fields require a 32-bit float");
_Static_assert(sizeof(struct _damiao_mit_payload) == DAMIAO_CAN_DATA_SIZE,
               "DaMiao MIT payload size mismatch");
_Static_assert(offsetof(struct _damiao_mit_payload, position) == 0U,
               "DaMiao MIT position offset mismatch");
_Static_assert(offsetof(struct _damiao_mit_payload, velocity) == 2U,
               "DaMiao MIT velocity offset mismatch");
_Static_assert(offsetof(struct _damiao_mit_payload, kp) == 3U,
               "DaMiao MIT Kp offset mismatch");
_Static_assert(offsetof(struct _damiao_mit_payload, kd) == 5U,
               "DaMiao MIT Kd offset mismatch");
_Static_assert(offsetof(struct _damiao_mit_payload, torque) == 6U,
               "DaMiao MIT torque offset mismatch");
_Static_assert(sizeof(struct _damiao_special_payload) == DAMIAO_CAN_DATA_SIZE,
               "DaMiao special payload size mismatch");
_Static_assert(offsetof(struct _damiao_special_payload, command) == 7U,
               "DaMiao special command offset mismatch");
_Static_assert(sizeof(struct _damiao_position_velocity_payload) ==
                   DAMIAO_CAN_DATA_SIZE,
               "DaMiao position/velocity payload size mismatch");
_Static_assert(offsetof(struct _damiao_position_velocity_payload, position_le) ==
                   0U,
               "DaMiao position offset mismatch");
_Static_assert(offsetof(struct _damiao_position_velocity_payload, velocity_le) ==
                   4U,
               "DaMiao velocity offset mismatch");
_Static_assert(sizeof(struct _damiao_velocity_payload) == sizeof(uint32_t),
               "DaMiao velocity payload size mismatch");
_Static_assert(offsetof(struct _damiao_velocity_payload, velocity_le) == 0U,
               "DaMiao velocity-only offset mismatch");
_Static_assert(sizeof(struct _damiao_feedback_payload) == DAMIAO_CAN_DATA_SIZE,
               "DaMiao feedback payload size mismatch");
_Static_assert(offsetof(struct _damiao_feedback_payload, status) == 0U,
               "DaMiao feedback status offset mismatch");
_Static_assert(offsetof(struct _damiao_feedback_payload, position) == 1U,
               "DaMiao feedback position offset mismatch");
_Static_assert(offsetof(struct _damiao_feedback_payload, velocity) == 3U,
               "DaMiao feedback velocity offset mismatch");
_Static_assert(offsetof(struct _damiao_feedback_payload, torque) == 4U,
               "DaMiao feedback torque offset mismatch");
_Static_assert(offsetof(struct _damiao_feedback_payload, mos_temp) == 6U,
               "DaMiao MOS temperature offset mismatch");
_Static_assert(offsetof(struct _damiao_feedback_payload, motor_temp) == 7U,
               "DaMiao motor temperature offset mismatch");
_Static_assert(sizeof(union _damiao_payload) == DAMIAO_CAN_DATA_SIZE,
               "DaMiao payload union size mismatch");
_Static_assert(_Alignof(union _damiao_payload) >= _Alignof(uint32_t),
               "DaMiao payload union alignment mismatch");
_Static_assert((offsetof(struct damiao_frame, data) % _Alignof(uint32_t)) == 0U,
               "DaMiao frame payload must be aligned");
_Static_assert(_Alignof(struct damiao_frame) >= _Alignof(uint32_t),
               "DaMiao frame alignment is too small");

static const uint8_t _damiao_special_prefix[7] = {
    0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU};

/// @brief 将 float 值钳位到 [minimum, maximum] 区间。NaN 返回 minimum。
static float _damiao_clamp(float value, float minimum, float maximum)
{
    if (!isfinite(value))
    {
        return minimum;
    }
    if (value < minimum)
    {
        return minimum;
    }
    if (value > maximum)
    {
        return maximum;
    }
    return value;
}

/// @brief 将 [-maximum, +maximum] 区间内的 float 值映射到无符号整数字段。
static uint16_t _damiao_float_to_uint(float value, float maximum, uint8_t bits)
{
    float span;
    uint32_t max_raw;
    float clamped;

    if ((bits == 0U) || (bits > 16U) || !isfinite(maximum) || (maximum <= 0.0F))
    {
        return ((bits > 0U) && (bits <= 16U)) ? (uint16_t)(1UL << (bits - 1U)) : 0U;
    }

    max_raw = (1UL << bits) - 1UL;
    clamped = _damiao_clamp(value, -maximum, maximum);
    span = ((clamped / maximum) + 1.0F) * 0.5F;
    return (uint16_t)(span * (float)max_raw);
}

/// @brief 从无符号整数字段还原出 [-maximum, +maximum] 区间内的 float 值。
static float _damiao_uint_to_float(uint16_t value_raw, float maximum, uint8_t bits)
{
    float span;
    uint32_t max_raw;
    uint32_t raw = value_raw;

    if ((bits == 0U) || (bits > 16U) || !isfinite(maximum) || (maximum <= 0.0F))
    {
        return 0.0F;
    }

    max_raw = (1UL << bits) - 1UL;
    if (raw > max_raw)
    {
        raw = max_raw;
    }

    span = (((float)raw * 2.0F) / (float)max_raw) - 1.0F;
    return span * maximum;
}

/// @brief 将弧度转换为以 `pi` 为单位的 Q64.31 位置值。
static int64_t _damiao_position_rad_to_fix(float position_rad)
{
    if (!isfinite(position_rad))
    {
        return 0;
    }
    const float position_fix = (position_rad * DAMIAO_Q31_SCALE) / DAMIAO_PI;

    if (position_fix >= (float)INT64_MAX)
    {
        return INT64_MAX;
    }
    if (position_fix <= (float)INT64_MIN)
    {
        return INT64_MIN;
    }

    return (int64_t)((position_fix >= 0.0F) ? (position_fix + 0.5F) : (position_fix - 0.5F));
}

/// @brief 将以 `pi` 为单位的 Q64.31 位置值转换为弧度。
static float _damiao_position_fix_to_rad(int64_t position_fix)
{
    return ((float)position_fix * DAMIAO_PI) / DAMIAO_Q31_SCALE;
}

/// @brief 将周期性位置反馈值编码进 16 位协议字段。
static uint16_t _damiao_position_feedback(int64_t position_fix, float maximum)
{
    const float period = maximum * 2.0F;
    float position;

    if (!isfinite(maximum) || (maximum <= 0.0F))
    {
        return 0x8000U;
    }

    position = _damiao_position_fix_to_rad(position_fix);
    if (!isfinite(position) || !isfinite(period) || (period <= 0.0F))
    {
        return 0x8000U;
    }
    position = fmodf(position + maximum, period);
    if (position < 0.0F)
    {
        position += period;
    }
    position -= maximum;

    position = _damiao_clamp(position, -maximum, maximum);
    return (uint16_t)((position + maximum) * 65535.0F / period);
}

/// @brief 解码并投递一个已校验的 MIT 模式负载。
static void _damiao_mit_frame(damiao_t self,
                              const struct _damiao_mit_payload *payload)
{
    struct damiao_message command = {0};
    uint16_t position_raw;
    uint16_t velocity_raw;
    uint16_t kp_raw;
    uint16_t kd_raw;
    uint16_t torque_raw;

    if (self->config.on_message == NULL)
    {
        return;
    }

    position_raw = U16_GET_FIELD(payload->position, 0U, 16U);
    velocity_raw = U16_GET_FIELD(payload->velocity, 0U, 12U);
    kp_raw = U16_GET_FIELD(payload->kp, 4U, 12U);
    kd_raw = U16_GET_FIELD(payload->kd, 0U, 12U);
    torque_raw = U16_GET_FIELD(payload->torque, 4U, 12U);

    command.type = DAMIAO_COMMAND_MIT;
    command.position = _damiao_position_rad_to_fix(
        _damiao_uint_to_float(position_raw, self->config.position_maximum, 16U));
    command.velocity = _damiao_uint_to_float(
        velocity_raw, self->config.velocity_maximum, 12U);
    command.kp = ((float)kp_raw * DAMIAO_KP_MAX) / 4095.0F;
    command.kd = ((float)kd_raw * DAMIAO_KD_MAX) / 4095.0F;
    command.torque = _damiao_uint_to_float(
        torque_raw, self->config.torque_maximum, 12U);

    self->config.on_message(self, &command);
}

/// @brief 解码并投递一个已校验的纯速度负载。
static void _damiao_velocity_frame(
    damiao_t self,
    const struct _damiao_velocity_payload *payload)
{
    struct damiao_message command = {0};
    const uint32_t velocity_bits = LE32_TO_CPU(payload->velocity_le);
    float velocity;

    if (self->config.on_message == NULL)
    {
        return;
    }

    (void)memcpy(&velocity, &velocity_bits, sizeof(velocity));
    if (!isfinite(velocity))
    {
        return;
    }

    command.type = DAMIAO_COMMAND_VELOCITY;
    command.position = 0;
    command.velocity = velocity;
    command.kp = 0.0F;
    command.kd = 0.0F;
    command.torque = 0.0F;

    self->config.on_message(self, &command);
}

/// @brief 解码并投递一个已校验的位置/速度负载。
static void _damiao_position_velocity_frame(
    damiao_t self,
    const struct _damiao_position_velocity_payload *payload)
{
    struct damiao_message command = {0};
    const uint32_t position_bits = LE32_TO_CPU(payload->position_le);
    const uint32_t velocity_bits = LE32_TO_CPU(payload->velocity_le);
    float position;
    float velocity;

    if (self->config.on_message == NULL)
    {
        return;
    }

    (void)memcpy(&position, &position_bits, sizeof(position));
    (void)memcpy(&velocity, &velocity_bits, sizeof(velocity));
    if (!isfinite(position) || !isfinite(velocity))
    {
        return;
    }

    command.type = DAMIAO_COMMAND_POSITION_VELOCITY;
    command.position = _damiao_position_rad_to_fix(position);
    command.velocity = velocity;
    command.kp = 0.0F;
    command.kd = 0.0F;
    command.torque = 0.0F;

    self->config.on_message(self, &command);
}

/// 公共 API

error_t damiao_init(damiao_t self, const struct damiao_config *config)
{
    DAMIAO_ASSERT(self != NULL, EINVAL);
    DAMIAO_ASSERT(config != NULL, EINVAL);

    if (!isfinite(config->position_maximum) ||
        !isfinite(config->velocity_maximum) ||
        !isfinite(config->torque_maximum) ||
        (config->position_maximum < FLT_MIN) ||
        (config->velocity_maximum < FLT_MIN) ||
        (config->torque_maximum < FLT_MIN) ||
        (config->position_maximum > (FLT_MAX * 0.5F)) ||
        (config->velocity_maximum > (FLT_MAX * 0.5F)) ||
        (config->torque_maximum > (FLT_MAX * 0.5F)) ||
        (config->id > 0x0FU) ||
        (config->master_id > 0x7FFUL))
    {
        return EINVAL;
    }

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;

    return 0;
}

damiao_t damiao_create(const struct damiao_config *config)
{
    damiao_t self;

    if (config == NULL)
    {
        return NULL;
    }
    self = (damiao_t)malloc(sizeof(struct damiao));
    if (self == NULL)
    {
        return NULL;
    }
    if (damiao_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t damiao_delete(damiao_t *self)
{
    DAMIAO_ASSERT(self != NULL, EINVAL);
    DAMIAO_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

error_t damiao_echo(damiao_t self,
                    const struct damiao_feedback *feedback)
{
    DAMIAO_ASSERT(self != NULL, EINVAL);
    DAMIAO_ASSERT(feedback != NULL, EINVAL);

    struct damiao_frame frame = {0};
    union _damiao_payload *payload =
        (union _damiao_payload *)(void *)frame.data;
    uint16_t position_raw;
    uint16_t velocity_raw;
    uint16_t torque_raw;
    uint16_t position_field = 0U;
    uint16_t velocity_field = 0U;
    uint16_t torque_field;

    if (self->config.on_send == NULL)
    {
        return ENODEV;
    }

    frame.id = self->config.master_id;
    frame.ide = 0U;
    frame.rtr = 0U;
    frame.dlc = DAMIAO_CAN_DATA_SIZE;

    position_raw = _damiao_position_feedback(feedback->position,
                                             self->config.position_maximum);
    velocity_raw = _damiao_float_to_uint(feedback->velocity,
                                         self->config.velocity_maximum, 12U);
    torque_raw = _damiao_float_to_uint(feedback->torque,
                                       self->config.torque_maximum, 12U);

    U8_SET_FIELD(payload->feedback.status, 0U, 4U, feedback->error_code);
    U8_SET_FIELD(payload->feedback.status, 4U, 4U, self->config.id);

    U16_SET_FIELD(position_field, 0U, 16U, position_raw);
    payload->feedback.position = position_field;

    U16_SET_FIELD(velocity_field, 0U, 12U, velocity_raw);
    payload->feedback.velocity = velocity_field;
    torque_field = payload->feedback.torque;
    U16_SET_FIELD(torque_field, 4U, 12U, torque_raw);
    payload->feedback.torque = torque_field;

    payload->feedback.mos_temp =
        (uint8_t)_damiao_clamp(feedback->mos_temp, 0.0F, 255.0F);
    payload->feedback.motor_temp =
        (uint8_t)_damiao_clamp(feedback->motor_temp, 0.0F, 255.0F);

    self->config.on_send(self, &frame);
    return 0;
}

error_t damiao_on_recv(damiao_t self, const struct damiao_frame *frame)
{
    DAMIAO_ASSERT(self != NULL, EINVAL);
    DAMIAO_ASSERT(frame != NULL, EINVAL);

    const union _damiao_payload *payload;
    uint32_t command_mode;

    if ((frame->ide != 0U) || (frame->rtr != 0U) ||
        (frame->id > 0x7FFUL) || (frame->dlc > DAMIAO_CAN_DATA_SIZE))
    {
        return 0;
    }
    if (frame->id == DAMIAO_REGISTER_ID)
    {
        if ((frame->dlc == DAMIAO_CAN_DATA_SIZE) &&
            (self->config.on_reg != NULL))
        {
            self->config.on_reg(self, frame);
        }
        return 0;
    }
    if (self->config.id != DAMIAO_ID_NODE(frame->id))
    {
        return 0;
    }

    command_mode = DAMIAO_ID_MODE(frame->id);
    switch (command_mode)
    {
    case DAMIAO_ID_MODE_MIT:
    {
        uint8_t special_command;
        bool is_special;

        if (frame->dlc != DAMIAO_CAN_DATA_SIZE)
        {
            return 0;
        }
        payload = (const union _damiao_payload *)(const void *)frame->data;
        special_command = payload->special.command;
        is_special =
            (memcmp(payload->special.prefix, _damiao_special_prefix,
                    sizeof(payload->special.prefix)) == 0) &&
            ((special_command == DAMIAO_CMD_ENABLE) ||
             (special_command == DAMIAO_CMD_DISABLE) ||
             (special_command == DAMIAO_CMD_SET_ZERO) ||
             (special_command == DAMIAO_CMD_CLR_FAULT));
        if (is_special)
        {
            if (self->config.on_special != NULL)
            {
                self->config.on_special(self, special_command);
            }
            return 0;
        }
        _damiao_mit_frame(self, &payload->mit);
        return 0;
    }
    case DAMIAO_ID_MODE_POSITION_VELOCITY:
        if (frame->dlc != DAMIAO_CAN_DATA_SIZE)
        {
            return 0;
        }
        payload = (const union _damiao_payload *)(const void *)frame->data;
        _damiao_position_velocity_frame(self, &payload->position_velocity);
        return 0;
    case DAMIAO_ID_MODE_VELOCITY:
        if (frame->dlc != sizeof(struct _damiao_velocity_payload))
        {
            return 0;
        }
        payload = (const union _damiao_payload *)(const void *)frame->data;
        _damiao_velocity_frame(self, &payload->velocity);
        return 0;
    default:
        return 0;
    }
}
