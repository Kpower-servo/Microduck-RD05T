/// @file  damiao_define.h
/// @brief DaMiao CAN 电机协议的公开类型与常量。
#ifndef _DAMIAO_DEFINE_H_
#define _DAMIAO_DEFINE_H_

#include "damiao_config.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#if !defined(__error_t_defined) && !defined(_ERROR_T_DEFINED)
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

#define DAMIAO_CAN_DATA_SIZE 8U

#define DAMIAO_CMD_ENABLE 0xFCU
#define DAMIAO_CMD_DISABLE 0xFDU
#define DAMIAO_CMD_SET_ZERO 0xFEU
#define DAMIAO_CMD_CLR_FAULT 0xFFU

#define DAMIAO_REGISTER_ID 0x7FFUL
#define DAMIAO_POSITION_VELOCITY_ID_MASK 0x100UL
#define DAMIAO_VELOCITY_ID_MASK 0x200UL
#define DAMIAO_COMMAND_ID_MASK 0x700UL

#define DAMIAO_KP_MAX 500.0F
#define DAMIAO_KD_MAX 5.0F

/// @brief DaMiao 解码后的命令类型。
typedef enum damiao_command_type
{
    DAMIAO_COMMAND_MIT = 0,
    DAMIAO_COMMAND_POSITION_VELOCITY,
    DAMIAO_COMMAND_VELOCITY
} damiao_command_type_t;

/// @brief DaMiao CAN 帧。
struct damiao_frame
{
    uint32_t id;
    uint8_t ide;
    uint8_t rtr;
    uint8_t dlc;
    _Alignas(uint32_t) uint8_t data[DAMIAO_CAN_DATA_SIZE];
};

/// @brief DaMiao 解码后的命令消息。
struct damiao_message
{
    damiao_command_type_t type;
    int64_t position;
    float velocity;
    float kp;
    float kd;
    float torque;
};

/// @brief 由应用层提供的 DaMiao 反馈数据。
struct damiao_feedback
{
    uint8_t error_code;
    int64_t position;
    float velocity;
    float torque;
    float mos_temp;
    float motor_temp;
};

struct damiao;
typedef struct damiao *damiao_t;

/// @brief DaMiao CAN 协议运行时配置。
struct damiao_config
{
    uint8_t id;
    uint32_t master_id;
    float torque_maximum;
    float velocity_maximum;
    float position_maximum;
    void (*on_reg)(damiao_t self, const struct damiao_frame *frame); ///< 可选的同步寄存器钩子；frame 仅在回调期间有效，允许同实例接收重入。
    void (*on_send)(damiao_t self, const struct damiao_frame *frame); ///< 可选的同步发送钩子；frame 仅在回调期间有效，允许同实例接收重入。
    void (*on_special)(damiao_t self, uint8_t command); ///< 可选的特殊命令钩子；允许同实例接收重入。
    void (*on_message)(damiao_t self, const struct damiao_message *message); ///< 可选的同步消息钩子；message 仅在回调期间有效，允许调用 damiao_echo 或同实例接收重入。
};

/// @brief DaMiao CAN 协议对象。
struct damiao
{
    struct damiao_config config;
};

#endif /* _DAMIAO_DEFINE_H_ */
