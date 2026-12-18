/// @file  utservo_define.h
/// @brief Unitree J288/S288 舵机协议的公开类型与常量。
#ifndef _UTSERVO_DEFINE_H_
#define _UTSERVO_DEFINE_H_

#include "utservo_config.h"

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if !defined(__error_t_defined) && !defined(_ERROR_T_DEFINED)
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

/* --- 帧长度 --- */

#define UTSERVO_CMD_SIZE  20U
#define UTSERVO_RESP_SIZE 26U

/* --- 帧头字节 --- */

#define UTSERVO_CMD_HEAD0  0xFEU
#define UTSERVO_CMD_HEAD1  0xEEU
#define UTSERVO_RESP_HEAD0 0xFCU
#define UTSERVO_RESP_HEAD1 0xEEU

/* --- 电机 ID 取值范围 --- */

#define UTSERVO_ID_MIN       0U
#define UTSERVO_ID_MAX       14U
#define UTSERVO_ID_BROADCAST 15U

/* --- mode 字节中各字段的位置（base.h 约定：偏移 0 = bit 7 MSB，偏移 7 = bit 0 LSB） --- */

#define UTSERVO_MODE_ID_OFFSET      4U
#define UTSERVO_MODE_ID_WIDTH       4U
#define UTSERVO_MODE_STATUS_OFFSET  1U
#define UTSERVO_MODE_STATUS_WIDTH   3U
#define UTSERVO_MODE_TIMEOUT_OFFSET 0U
#define UTSERVO_MODE_TIMEOUT_WIDTH  1U

/* --- U16 组合字中 OutPos / ExFlag 字段的位置 --- */

#define UTSERVO_OUTPOS_OFFSET 3U
#define UTSERVO_OUTPOS_WIDTH  13U
#define UTSERVO_EXFLAG_OFFSET 0U
#define UTSERVO_EXFLAG_WIDTH  3U

/* --- 浮点缩放因子（用于与物理单位相互换算） --- */

#define UTSERVO_TORQUE_SCALE_F  256000.0F
#define UTSERVO_SPEED_SCALE_F   (2.56F / 6.283185307179586F)
#define UTSERVO_POSITION_SCALE_F (32768.0F / 6.283185307179586F)
#define UTSERVO_KP_SCALE_F      1280000.0F
#define UTSERVO_KD_SCALE_F      128000000.0F

/* --- 电压：原始值 255 = 127.5 V --- */

#define UTSERVO_VOLTAGE_SCALE_F 0.5F

/* --- CRC32 覆盖范围 --- */

#define UTSERVO_CMD_CRC_COVER_BYTES   16U
#define UTSERVO_RESP_CRC_COVER_BYTES  20U
#define UTSERVO_RESP_CRC_COVER_OFFSET 2U

/* --- CRC32 常量 --- */

#define UTSERVO_CRC32_POLY 0x04C11DB7UL
#define UTSERVO_CRC32_INIT  0xFFFFFFFFUL

/* --- mode 枚举 --- */

/// @brief 舵机工作模式。
typedef enum utservo_mode
{
    UTSERVO_MODE_LOCKED = 0,
    UTSERVO_MODE_FOC    = 1
} utservo_mode_t;

/* --- 错误码位掩码 --- */

#define UTSERVO_ERROR_OVERCURRENT     0x00000001UL
#define UTSERVO_ERROR_TRANSIENT_OV    0x00000002UL
#define UTSERVO_ERROR_OVERVOLTAGE     0x00000004UL
#define UTSERVO_ERROR_UNDERVOLTAGE    0x00000008UL
#define UTSERVO_ERROR_CHIP_OVERTEMP   0x00000010UL
#define UTSERVO_ERROR_MOS_OVERTEMP    0x00000020UL
#define UTSERVO_ERROR_MOS_TEMP_ANOMALY 0x00000040UL
#define UTSERVO_ERROR_SHELL_OVERTEMP  0x00000080UL
#define UTSERVO_ERROR_SHELL_TEMP_ANOMALY 0x00000100UL
#define UTSERVO_ERROR_WINDING_OVERTEMP 0x00000200UL
#define UTSERVO_ERROR_ROTOR_ENCODER1  0x00000400UL
#define UTSERVO_ERROR_ROTOR_ENCODER2  0x00000800UL
#define UTSERVO_ERROR_OUTPUT_ENCODER  0x00001000UL
#define UTSERVO_ERROR_STORAGE_DATA    0x00002000UL
#define UTSERVO_ERROR_ABNORMAL_RESET  0x00004000UL
#define UTSERVO_ERROR_WAIT_UNLOCK     0x00008000UL
#define UTSERVO_ERROR_DRIVER_VERIFY   0x00010000UL
#define UTSERVO_ERROR_CALIB_MODE      0x00020000UL
#define UTSERVO_ERROR_COMM_CHECK      0x00040000UL
#define UTSERVO_ERROR_FW_VERSION_LOW  0x00080000UL
#define UTSERVO_ERROR_FW_MODEL        0x00100000UL
#define UTSERVO_ERROR_ENCODER_ANGLE   0x00200000UL

/* --- 警告码位掩码 --- */

#define UTSERVO_WARN_LOW_VOLTAGE_POWER 0x01U

/* --- 命令描述符（面向应用层的取值） --- */

/// @brief 需要打包进 20 字节线上帧的舵机命令参数。
struct utservo_command
{
    uint8_t motor_id;       ///< 舵机 ID 0..14，15 = 广播（无应答）。
    utservo_mode_t mode;    ///< 工作模式。
    bool timeout_enable;    ///< true = 启用 1 秒超时保护。
    int16_t torque;         ///< 期望的转子力矩，256000 = 1 Nm。
    int16_t speed;          ///< 期望的转子转速，2.56/2pi = 1 rad/s。
    int32_t position;       ///< 期望的转子位置，32768/2pi = 1 rad。
    int16_t kp;             ///< 位置刚度，1280000 = 1 Nm/rad。
    int16_t kd;             ///< 阻尼系数，128000000 = 1 Nm/(rad/s)。
};

/* --- 反馈描述符（从 26 字节线上帧解析得到） --- */

/// @brief 从 26 字节应答帧解析出的舵机反馈。
struct utservo_feedback
{
    uint8_t motor_id;       ///< 应答舵机的 ID。
    utservo_mode_t mode;    ///< 当前工作模式。
    bool timeout_flag;      ///< true = 已触发超时保护。
    int8_t temp;            ///< 外壳温度，-128..127 摄氏度。
    uint8_t sensor_temp;    ///< 绕组温度，0..255 摄氏度。
    float voltage;          ///< 母线电压，0..127.5 V。
    int16_t torque;         ///< 当前转子力矩，256000 = 1 Nm。
    int16_t speed;          ///< 当前转子转速，2.56/2pi = 1 rad/s。
    int32_t position;       ///< 当前转子位置，32768/2pi = 1 rad。
    uint32_t error_code;    ///< 错误位掩码，0 = 正常。
    uint16_t output_pos;    ///< 输出编码器，8192 = 1 转（13 位）。
    uint8_t warning;        ///< 警告码（3 位）。
};

/* --- 句柄类型 --- */

struct utservo;
typedef struct utservo *utservo_t;

/* --- 运行时配置 --- */

/// @brief Utservo 协议实例配置。
struct utservo_config
{
    uint8_t motor_id; ///< 本实例的默认舵机 ID 0..14；命令可以在每次调用时覆盖该值。
};

/* --- 实例对象 --- */

/// @brief Utservo 协议实例。
struct utservo
{
    struct utservo_config config;
};

#endif /* _UTSERVO_DEFINE_H_ */
