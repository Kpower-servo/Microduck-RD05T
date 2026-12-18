/// @file  canopen_slave_402.h
/// @brief 经典 CANopen CiA-402 伺服驱动剖面接口。
#ifndef _CANOPEN_SLAVE_402_H_
#define _CANOPEN_SLAVE_402_H_

#include "canopen_config.h"

#ifdef __cplusplus
extern "C"
{
#endif

#if CANOPEN_ENABLE_402

#include "canopen_define.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// CiA-402 规定的 PDS（Power Drive System，功率驱动系统）状态机状态。
typedef enum canopen_402_state
{
    CANOPEN_402_NOT_READY_TO_SWITCH_ON = 0,
    CANOPEN_402_SWITCH_ON_DISABLED     = 1,
    CANOPEN_402_READY_TO_SWITCH_ON     = 2,
    CANOPEN_402_SWITCHED_ON            = 3,
    CANOPEN_402_OPERATION_ENABLED      = 4,
    CANOPEN_402_QUICK_STOP_ACTIVE      = 5,
    CANOPEN_402_FAULT_REACTION_ACTIVE  = 6,
    CANOPEN_402_FAULT                  = 7,
} canopen_402_state_t;

/// CiA-402 规定的控制字位定义。
#define CANOPEN_402_CW_SWITCH_ON      (1U << 0)
#define CANOPEN_402_CW_ENABLE_VOLTAGE (1U << 1)
#define CANOPEN_402_CW_QUICK_STOP     (1U << 2)
#define CANOPEN_402_CW_ENABLE_OP      (1U << 3)
#define CANOPEN_402_CW_NEW_SET_POINT  (1U << 4)
#define CANOPEN_402_CW_CHANGE_SET_IMM (1U << 5)
#define CANOPEN_402_CW_FAULT_RESET    (1U << 7)
#define CANOPEN_402_CW_HALT           (1U << 8)

/// CiA-402 规定的状态字位定义。
#define CANOPEN_402_SW_READY_TO_SWITCH_ON  (1U << 0)
#define CANOPEN_402_SW_SWITCHED_ON         (1U << 1)
#define CANOPEN_402_SW_OPERATION_ENABLED   (1U << 2)
#define CANOPEN_402_SW_FAULT               (1U << 3)
#define CANOPEN_402_SW_VOLTAGE_ENABLED     (1U << 4)
#define CANOPEN_402_SW_QUICK_STOP          (1U << 5)
#define CANOPEN_402_SW_SWITCH_ON_DISABLED  (1U << 6)
#define CANOPEN_402_SW_TARGET_REACHED      (1U << 10)
#define CANOPEN_402_SW_INTERNAL_LIMIT      (1U << 11)

/// 运行模式定义。
#define CANOPEN_402_MODE_NO_MODE       0U
#define CANOPEN_402_MODE_PP            1U   ///< Profile Position（轮廓位置）
#define CANOPEN_402_MODE_PV            3U   ///< Profile Velocity（轮廓速度）
#define CANOPEN_402_MODE_HM            6U   ///< Homing（回零）
#define CANOPEN_402_MODE_IP            7U   ///< Interpolated Position（插补位置）
#define CANOPEN_402_MODE_CSP           8U   ///< Cyclic Sync Position（周期同步位置）
#define CANOPEN_402_MODE_CSV           9U   ///< Cyclic Sync Velocity（周期同步速度）
#define CANOPEN_402_MODE_CST          10U   ///< Cyclic Sync Torque（周期同步转矩）

/// @brief CiA-402 伺服驱动剖面运行时上下文。
struct canopen_402
{
    canopen_402_state_t state;
    uint8_t mode;               ///< 当前运行模式（0x6061）
    int32_t target_position;    ///< 0x607A
    int32_t actual_position;    ///< 0x6064
    int32_t target_velocity;    ///< 0x60FF
    int32_t actual_velocity;    ///< 0x606C
    int16_t target_torque;      ///< 0x6071
    int16_t actual_torque;      ///< 0x6077
    uint32_t profile_velocity;  ///< 0x6081
    uint32_t profile_accel;     ///< 0x6083
    uint32_t profile_decel;     ///< 0x6084
    uint32_t quick_stop_decel;  ///< 0x6085
    int8_t homing_method;       ///< 0x6098
    uint16_t controlword;
    uint16_t statusword;
    bool fault;                 ///< 由应用置位以触发故障
    uint16_t fault_code;        ///< 0x603F
    uint32_t supported_modes;   ///< 0x6502 位掩码（bit 0 = PP，bit 2 = PV 等）
};

/// @brief 初始化一个 CiA-402 伺服驱动剖面实例。
/// @param self [out] 由调用方拥有的存储空间，在实例存活期间保持有效。
/// @param supported_modes [in] 支持的运行模式位掩码（bit 0 = PP，bit 2 = PV，bit 5 = HM 等）。
void canopen_402_init(struct canopen_402 *self, uint32_t supported_modes);

/// @brief 通过 CiA-402 对象字典路由一个对象字典请求。
/// @param self [in,out] 已初始化的 CiA-402 实例。
/// @param req [in,out] 对象字典请求；操作与数据被同步消费/返回。
/// @return 成功返回 CANOPEN_ABORT_NONE，未被占用的对象返回 CANOPEN_ABORT_NOT_EXIST，或返回具体的中止码。
canopen_abort_code_t canopen_402_od(struct canopen_402 *self,
                                    struct canopen_od_request *req);

/// @brief 获取反映当前 PDS 状态的合成状态字。
/// @param self [in] 已初始化的 CiA-402 实例。
/// @return 当前 16 位状态字，包含 PDS 状态位。
uint16_t canopen_402_statusword_get(const struct canopen_402 *self);

/// @brief 获取当前 PDS 状态。
/// @param self [in] 已初始化的 CiA-402 实例。
/// @return 当前 PDS 状态机状态。
canopen_402_state_t canopen_402_state_get(const struct canopen_402 *self);

/// @brief 由应用更新实际位置与实际速度。
/// @param self [in,out] 已初始化的 CiA-402 实例。
/// @param position [in] 最新实际位置（0x6064）。
/// @param velocity [in] 最新实际速度（0x606C）。
void canopen_402_position_update(struct canopen_402 *self,
                                 int32_t position, int32_t velocity);

/// @brief 由应用设置故障状态。
/// @param self [in,out] 已初始化的 CiA-402 实例。
/// @param code [in] 要存入 0x603F 的故障码。
void canopen_402_fault_set(struct canopen_402 *self, uint16_t code);

/// @brief 清除故障状态 —— 在下一次 poll 迭代之前调用。
/// @param self [in,out] 已初始化的 CiA-402 实例。
void canopen_402_fault_clear(struct canopen_402 *self);

#endif /* CANOPEN_ENABLE_402 */

#ifdef __cplusplus
}
#endif

#endif /* _CANOPEN_SLAVE_402_H_ */
