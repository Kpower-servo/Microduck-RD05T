/// @file  utservo.c
/// @brief Unitree J288/S288 舵机协议实现。
#include "utservo.h"

#include "base.h"

#include <stdlib.h>
#include <string.h>

/* --- 紧凑打包的线上帧视图 --- */

#pragma pack(push, 1)

/// @brief 20 字节命令帧的线上布局（所有字段均为小端）。
struct _utservo_cmd_wire
{
    uint8_t  head[2];
    uint8_t  mode;
    uint8_t  reserved;
    uint16_t torque;
    uint16_t speed;
    uint32_t position;
    uint16_t kp;
    uint16_t kd;
    uint32_t crc32;
};

/// @brief 26 字节应答帧的线上布局（所有字段均为小端）。
/// @details 原始的 MotorData_t 结构体在偏移 0 处包含 2 字节的 NoUse 填充，
///          用于实现 4 字节对齐。这两个字节在实际线上帧中已被移除，
///          因此 head[0] 就是线上帧的第一个字节。
struct _utservo_resp_wire
{
    uint8_t  head[2];
    uint8_t  mode;
    int8_t   temp;
    uint8_t  sensor;
    uint8_t  vol;
    uint16_t torque;
    uint16_t speed;
    uint32_t position;
    uint32_t merror;
    uint16_t outpos_exflag;
    uint16_t reserved;
    uint32_t crc32;
};

#pragma pack(pop)

_Static_assert(sizeof(struct _utservo_cmd_wire) == UTSERVO_CMD_SIZE,
               "utservo command wire size mismatch");
_Static_assert(sizeof(struct _utservo_resp_wire) == UTSERVO_RESP_SIZE,
               "utservo response wire size mismatch");

_Static_assert(offsetof(struct _utservo_cmd_wire, head) == 0U,
               "utservo cmd head offset");
_Static_assert(offsetof(struct _utservo_cmd_wire, mode) == 2U,
               "utservo cmd mode offset");
_Static_assert(offsetof(struct _utservo_cmd_wire, torque) == 4U,
               "utservo cmd torque offset");
_Static_assert(offsetof(struct _utservo_cmd_wire, speed) == 6U,
               "utservo cmd speed offset");
_Static_assert(offsetof(struct _utservo_cmd_wire, position) == 8U,
               "utservo cmd position offset");
_Static_assert(offsetof(struct _utservo_cmd_wire, kp) == 12U,
               "utservo cmd kp offset");
_Static_assert(offsetof(struct _utservo_cmd_wire, kd) == 14U,
               "utservo cmd kd offset");
_Static_assert(offsetof(struct _utservo_cmd_wire, crc32) == 16U,
               "utservo cmd crc32 offset");

_Static_assert(offsetof(struct _utservo_resp_wire, head) == 0U,
               "utservo resp head offset");
_Static_assert(offsetof(struct _utservo_resp_wire, mode) == 2U,
               "utservo resp mode offset");
_Static_assert(offsetof(struct _utservo_resp_wire, temp) == 3U,
               "utservo resp temp offset");
_Static_assert(offsetof(struct _utservo_resp_wire, sensor) == 4U,
               "utservo resp sensor offset");
_Static_assert(offsetof(struct _utservo_resp_wire, vol) == 5U,
               "utservo resp vol offset");
_Static_assert(offsetof(struct _utservo_resp_wire, torque) == 6U,
               "utservo resp torque offset");
_Static_assert(offsetof(struct _utservo_resp_wire, speed) == 8U,
               "utservo resp speed offset");
_Static_assert(offsetof(struct _utservo_resp_wire, position) == 10U,
               "utservo resp position offset");
_Static_assert(offsetof(struct _utservo_resp_wire, merror) == 14U,
               "utservo resp merror offset");
_Static_assert(offsetof(struct _utservo_resp_wire, outpos_exflag) == 18U,
               "utservo resp outpos_exflag offset");
_Static_assert(offsetof(struct _utservo_resp_wire, reserved) == 20U,
               "utservo resp reserved offset");
_Static_assert(offsetof(struct _utservo_resp_wire, crc32) == 22U,
               "utservo resp crc32 offset");

/* --- CRC32 计算 --- */

/// @brief 使用 Unitree 舵机算法计算 CRC32。
/// @details 多项式 0x04C11DB7，初值 0xFFFFFFFF。输入被当作
///          小端 32 位字的序列处理，每个字按 MSB 优先处理。
///          `byte_len` 必须是 4 的整数倍。
/// @param data     [in] 输入字节。
/// @param byte_len [in] 字节数（必须是 4 的整数倍）。
/// @return CRC32 值。
uint32_t utservo_crc32(const uint8_t *data, uint32_t byte_len)
{
    uint32_t crc  = UTSERVO_CRC32_INIT;
    uint32_t word_count = byte_len / 4U;
    const uint32_t poly = UTSERVO_CRC32_POLY;

    for (uint32_t i = 0U; i < word_count; i++)
    {
        uint32_t word;
        (void)memcpy(&word, &data[i * 4U], sizeof(word));

        uint32_t xbit = 0x80000000UL;
        for (uint32_t bits = 0U; bits < 32U; bits++)
        {
            if (crc & 0x80000000UL)
            {
                crc = (crc << 1U) ^ poly;
            }
            else
            {
                crc <<= 1U;
            }
            if (word & xbit)
            {
                crc ^= poly;
            }
            xbit >>= 1U;
        }
    }
    return crc;
}

/* --- 公开 API --- */

error_t utservo_init(utservo_t self, const struct utservo_config *config)
{
    UTSERVO_ASSERT(self != NULL, EINVAL);
    UTSERVO_ASSERT(config != NULL, EINVAL);

    if (config->motor_id > UTSERVO_ID_BROADCAST)
    {
        return EINVAL;
    }

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;

    return 0;
}

utservo_t utservo_create(const struct utservo_config *config)
{
    utservo_t self;

    if (config == NULL)
    {
        return NULL;
    }
    self = (utservo_t)malloc(sizeof(struct utservo));
    if (self == NULL)
    {
        return NULL;
    }
    if (utservo_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t utservo_delete(utservo_t *self)
{
    UTSERVO_ASSERT(self != NULL, EINVAL);
    UTSERVO_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

error_t utservo_build_command(const struct utservo_command *cmd,
                              uint8_t *frame_buf,
                              uint32_t buf_size)
{
    UTSERVO_ASSERT(cmd != NULL, EINVAL);
    UTSERVO_ASSERT(frame_buf != NULL, EINVAL);

    if (buf_size < UTSERVO_CMD_SIZE)
    {
        return ENOSPC;
    }
    if (cmd->motor_id > UTSERVO_ID_BROADCAST)
    {
        return EDOM;
    }

    struct _utservo_cmd_wire *w = (struct _utservo_cmd_wire *)(void *)frame_buf;
    (void)memset(w, 0, UTSERVO_CMD_SIZE);

    w->head[0] = UTSERVO_CMD_HEAD0;
    w->head[1] = UTSERVO_CMD_HEAD1;

    U8_SET_FIELD(w->mode, UTSERVO_MODE_ID_OFFSET, UTSERVO_MODE_ID_WIDTH,
                 cmd->motor_id);
    U8_SET_FIELD(w->mode, UTSERVO_MODE_STATUS_OFFSET, UTSERVO_MODE_STATUS_WIDTH,
                 (uint8_t)cmd->mode);
    U8_SET_FIELD(w->mode, UTSERVO_MODE_TIMEOUT_OFFSET, UTSERVO_MODE_TIMEOUT_WIDTH,
                 cmd->timeout_enable ? 1U : 0U);

    w->reserved = 0U;

    w->torque   = CPU_TO_LE16((uint16_t)cmd->torque);
    w->speed    = CPU_TO_LE16((uint16_t)cmd->speed);
    w->position = CPU_TO_LE32((uint32_t)cmd->position);
    w->kp       = CPU_TO_LE16((uint16_t)cmd->kp);
    w->kd       = CPU_TO_LE16((uint16_t)cmd->kd);

    w->crc32 = utservo_crc32(frame_buf, UTSERVO_CMD_CRC_COVER_BYTES);

    return 0;
}

error_t utservo_parse_response(const uint8_t *frame_buf,
                               uint32_t buf_size,
                               struct utservo_feedback *fb)
{
    UTSERVO_ASSERT(frame_buf != NULL, EINVAL);
    UTSERVO_ASSERT(fb != NULL, EINVAL);

    if (buf_size < UTSERVO_RESP_SIZE)
    {
        return ENOSPC;
    }

    const struct _utservo_resp_wire *w =
        (const struct _utservo_resp_wire *)(const void *)frame_buf;

    /* 校验帧头 */
    if ((w->head[0] != UTSERVO_RESP_HEAD0) || (w->head[1] != UTSERVO_RESP_HEAD1))
    {
        return EINVAL;
    }

    /* 校验 CRC —— 覆盖 mode 到 reserved（从偏移 2 开始的 20 字节） */
    {
        const uint32_t computed =
            utservo_crc32(&frame_buf[UTSERVO_RESP_CRC_COVER_OFFSET],
                          UTSERVO_RESP_CRC_COVER_BYTES);
        if (computed != LE32_TO_CPU(w->crc32))
        {
            return EINVAL;
        }
    }

    /* 提取各字段 */
    const uint8_t mode_byte = w->mode;
    const uint16_t raw_outpos_exflag = LE16_TO_CPU(w->outpos_exflag);

    fb->motor_id = U8_GET_FIELD(mode_byte, UTSERVO_MODE_ID_OFFSET,
                                UTSERVO_MODE_ID_WIDTH);
    fb->mode = (utservo_mode_t)U8_GET_FIELD(mode_byte,
                                            UTSERVO_MODE_STATUS_OFFSET,
                                            UTSERVO_MODE_STATUS_WIDTH);
    fb->timeout_flag = (U8_GET_FIELD(mode_byte, UTSERVO_MODE_TIMEOUT_OFFSET,
                                     UTSERVO_MODE_TIMEOUT_WIDTH) != 0U);

    fb->temp        = w->temp;
    fb->sensor_temp = w->sensor;
    fb->voltage     = (float)w->vol * UTSERVO_VOLTAGE_SCALE_F;

    fb->torque   = (int16_t)LE16_TO_CPU(w->torque);
    fb->speed    = (int16_t)LE16_TO_CPU(w->speed);
    fb->position = (int32_t)LE32_TO_CPU(w->position);
    fb->error_code = LE32_TO_CPU(w->merror);

    fb->output_pos = (uint16_t)U16_GET_FIELD(raw_outpos_exflag,
                                             UTSERVO_OUTPOS_OFFSET,
                                             UTSERVO_OUTPOS_WIDTH);
    fb->warning = (uint8_t)U16_GET_FIELD(raw_outpos_exflag,
                                         UTSERVO_EXFLAG_OFFSET,
                                         UTSERVO_EXFLAG_WIDTH);

    return 0;
}
