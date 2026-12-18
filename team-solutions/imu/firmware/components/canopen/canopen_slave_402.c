/// @file  canopen_slave_402.c
/// @brief 经典 CANopen CiA-402 伺服驱动剖面实现。
#include "canopen_slave_402.h"

#if CANOPEN_ENABLE_402

#include "canopen.h"

#include "../base/base.h"

#include <string.h>

/// @brief 组装 PDO 参数的路由表查找项（子索引 + 长度）。
/// @brief 根据控制字位执行一次 PDS 状态机迁移。
static void _canopen_402_state_machine(struct canopen_402 *self)
{
    uint16_t cw = self->controlword;
    bool switch_on      = (cw & CANOPEN_402_CW_SWITCH_ON) != 0U;
    bool enable_voltage = (cw & CANOPEN_402_CW_ENABLE_VOLTAGE) != 0U;
    bool quick_stop     = (cw & CANOPEN_402_CW_QUICK_STOP) != 0U;
    bool enable_op      = (cw & CANOPEN_402_CW_ENABLE_OP) != 0U;
    bool fault_reset    = (cw & CANOPEN_402_CW_FAULT_RESET) != 0U;

    switch (self->state)
    {
    case CANOPEN_402_NOT_READY_TO_SWITCH_ON:
        /* 自动迁移到 Switch On Disabled */
        self->state = CANOPEN_402_SWITCH_ON_DISABLED;
        break;

    case CANOPEN_402_SWITCH_ON_DISABLED:
        if (!quick_stop)
        {
            /* Quick Stop 位恒为 1；0 = 触发快速停止 */
        }
        else if (enable_voltage && !switch_on)
        {
            /* 迁移 2：Shutdown */
            self->state = CANOPEN_402_READY_TO_SWITCH_ON;
        }
        break;

    case CANOPEN_402_READY_TO_SWITCH_ON:
        if (!quick_stop)
        {
            /* 迁移 10：Quick Stop（自 Ready） */
            self->state = CANOPEN_402_QUICK_STOP_ACTIVE;
        }
        else if (!enable_voltage)
        {
            /* 迁移 9：Disable Voltage */
            self->state = CANOPEN_402_SWITCH_ON_DISABLED;
        }
        else if (switch_on && !enable_op)
        {
            /* 迁移 3：Switch On */
            self->state = CANOPEN_402_SWITCHED_ON;
        }
        break;

    case CANOPEN_402_SWITCHED_ON:
        if (!quick_stop)
        {
            /* 迁移 10：Quick Stop（自 Switched On） */
            self->state = CANOPEN_402_QUICK_STOP_ACTIVE;
        }
        else if (!enable_voltage)
        {
            /* 迁移 9：Disable Voltage */
            self->state = CANOPEN_402_SWITCH_ON_DISABLED;
        }
        else if (!switch_on)
        {
            /* 迁移 6：Shutdown */
            self->state = CANOPEN_402_READY_TO_SWITCH_ON;
        }
        else if (enable_op)
        {
            /* 迁移 4：Enable Operation */
            self->state = CANOPEN_402_OPERATION_ENABLED;
        }
        break;

    case CANOPEN_402_OPERATION_ENABLED:
        if (!quick_stop)
        {
            /* 迁移 10：Quick Stop（自 Enabled） */
            self->state = CANOPEN_402_QUICK_STOP_ACTIVE;
        }
        else if (!enable_voltage)
        {
            /* 迁移 9：Disable Voltage */
            self->state = CANOPEN_402_SWITCH_ON_DISABLED;
        }
        else if (!switch_on)
        {
            /* 迁移 5：Disable Operation */
            self->state = CANOPEN_402_SWITCHED_ON;
        }
        else if (!enable_op)
        {
            /* 迁移 5：Disable Operation */
            self->state = CANOPEN_402_SWITCHED_ON;
        }
        break;

    case CANOPEN_402_QUICK_STOP_ACTIVE:
        if (!enable_voltage)
        {
            /* 迁移 12：Disable Voltage */
            self->state = CANOPEN_402_SWITCH_ON_DISABLED;
        }
        else if (quick_stop && enable_voltage)
        {
            /* 迁移 11：快速停止完成 → Switch On Disabled */
            self->state = CANOPEN_402_SWITCH_ON_DISABLED;
        }
        break;

    case CANOPEN_402_FAULT:
        if (fault_reset)
        {
            /* 迁移 15：Fault Reset */
            if (enable_voltage && quick_stop)
            {
                self->state = CANOPEN_402_SWITCH_ON_DISABLED;
                self->fault = false;
                self->fault_code = 0U;
            }
        }
        break;

    case CANOPEN_402_FAULT_REACTION_ACTIVE:
        /* 自动迁移 */
        self->state = CANOPEN_402_FAULT;
        break;

    default:
        break;
    }

    /* 检查由应用触发的诊断故障 */
    if (self->fault && self->state != CANOPEN_402_FAULT &&
        self->state != CANOPEN_402_FAULT_REACTION_ACTIVE)
    {
        self->state = CANOPEN_402_FAULT_REACTION_ACTIVE;
    }
}

/// @brief 根据当前 PDS 状态组装状态字。
static uint16_t _canopen_402_statusword_build(const struct canopen_402 *self)
{
    uint16_t sw = 0U;

    switch (self->state)
    {
    case CANOPEN_402_NOT_READY_TO_SWITCH_ON:
        sw |= CANOPEN_402_SW_VOLTAGE_ENABLED;
        break;
    case CANOPEN_402_SWITCH_ON_DISABLED:
        sw |= CANOPEN_402_SW_SWITCH_ON_DISABLED;
        break;
    case CANOPEN_402_READY_TO_SWITCH_ON:
        sw |= CANOPEN_402_SW_READY_TO_SWITCH_ON;
        break;
    case CANOPEN_402_SWITCHED_ON:
        sw |= CANOPEN_402_SW_READY_TO_SWITCH_ON | CANOPEN_402_SW_SWITCHED_ON;
        break;
    case CANOPEN_402_OPERATION_ENABLED:
        sw |= CANOPEN_402_SW_READY_TO_SWITCH_ON | CANOPEN_402_SW_SWITCHED_ON |
              CANOPEN_402_SW_OPERATION_ENABLED;
        break;
    case CANOPEN_402_QUICK_STOP_ACTIVE:
        sw |= CANOPEN_402_SW_READY_TO_SWITCH_ON | CANOPEN_402_SW_SWITCHED_ON |
              CANOPEN_402_SW_QUICK_STOP;
        break;
    case CANOPEN_402_FAULT_REACTION_ACTIVE:
        sw |= CANOPEN_402_SW_FAULT | CANOPEN_402_SW_READY_TO_SWITCH_ON |
              CANOPEN_402_SW_SWITCHED_ON | CANOPEN_402_SW_OPERATION_ENABLED;
        break;
    case CANOPEN_402_FAULT:
        sw |= CANOPEN_402_SW_FAULT;
        break;
    }

    /* 在电压有效的状态下置位电压使能 */
    if (self->state != CANOPEN_402_NOT_READY_TO_SWITCH_ON &&
        self->state != CANOPEN_402_FAULT)
    {
        sw |= CANOPEN_402_SW_VOLTAGE_ENABLED;
    }

    /* 目标已到达 —— 由应用置位（默认为 true） */
    sw |= CANOPEN_402_SW_TARGET_REACHED;

    return sw;
}

/// @brief 处理 CiA-402 对象的 OD QUERY。
static canopen_abort_code_t _canopen_402_od_query(
    struct canopen_402 *self, struct canopen_od_request *req)
{
    (void)self;
    switch (req->index)
    {
    case 0x1001U: /* 错误寄存器 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED8;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 1U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x603FU: /* 错误码 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED16;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 2U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6040U: /* 控制字 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED16;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 2U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6041U: /* 状态字 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED16;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 2U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6060U: /* 运行模式 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER8;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 1U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6061U: /* 运行模式显示 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER8;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 1U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6064U: /* 实际位置 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x606CU: /* 实际速度 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6071U: /* 目标转矩 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER16;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 2U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6077U: /* 实际转矩 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER16;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 2U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x607AU: /* 目标位置 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6081U: /* 轮廓速度 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6083U: /* 轮廓加速度 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6084U: /* 轮廓减速度 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6085U: /* 快速停止减速度 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6098U: /* 回零方式 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER8;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 1U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x60FFU: /* 目标速度 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case 0x6502U: /* 支持的驱动模式 */
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

/// @brief 处理 CiA-402 对象的 OD READ。
static canopen_abort_code_t _canopen_402_od_read(
    struct canopen_402 *self, struct canopen_od_request *req)
{
    /* 用于将标量值读入请求缓冲区的辅助缓冲 */
    uint8_t buf[8];
    uint32_t remaining;
    uint32_t length;
    uint32_t size;

    switch (req->index)
    {
    case 0x1001U: /* 错误寄存器 */
        buf[0] = self->fault ? 1U : 0U;
        size = 1U;
        break;

    case 0x603FU: /* 错误码 */
    {
        uint16_t code_le = CPU_TO_LE16(self->fault_code);
        (void)memcpy(buf, &code_le, sizeof(code_le));
        size = 2U;
        break;
    }

    case 0x6040U: /* 控制字 */
    {
        uint16_t cw_le = CPU_TO_LE16(self->controlword);
        (void)memcpy(buf, &cw_le, sizeof(cw_le));
        size = 2U;
        break;
    }

    case 0x6041U: /* 状态字 */
    {
        uint16_t sw = _canopen_402_statusword_build(self);
        uint16_t sw_le = CPU_TO_LE16(sw);
        (void)memcpy(buf, &sw_le, sizeof(sw_le));
        size = 2U;
        break;
    }

    case 0x6060U: /* 运行模式 */
        buf[0] = self->mode;
        size = 1U;
        break;

    case 0x6061U: /* 运行模式显示 */
        buf[0] = self->mode;
        size = 1U;
        break;

    case 0x6064U: /* 实际位置 */
    {
        int32_t pos_le = (int32_t)CPU_TO_LE32((uint32_t)self->actual_position);
        (void)memcpy(buf, &pos_le, sizeof(pos_le));
        size = 4U;
        break;
    }

    case 0x606CU: /* 实际速度 */
    {
        int32_t vel_le = (int32_t)CPU_TO_LE32((uint32_t)self->actual_velocity);
        (void)memcpy(buf, &vel_le, sizeof(vel_le));
        size = 4U;
        break;
    }

    case 0x6071U: /* 目标转矩 */
    {
        uint16_t torq_le = CPU_TO_LE16((uint16_t)self->target_torque);
        (void)memcpy(buf, &torq_le, sizeof(torq_le));
        size = 2U;
        break;
    }

    case 0x6077U: /* 实际转矩 */
    {
        uint16_t torq_le = CPU_TO_LE16((uint16_t)self->actual_torque);
        (void)memcpy(buf, &torq_le, sizeof(torq_le));
        size = 2U;
        break;
    }

    case 0x607AU: /* 目标位置 */
    {
        int32_t tpos_le = (int32_t)CPU_TO_LE32((uint32_t)self->target_position);
        (void)memcpy(buf, &tpos_le, sizeof(tpos_le));
        size = 4U;
        break;
    }

    case 0x6081U: /* 轮廓速度 */
    {
        uint32_t pv_le = CPU_TO_LE32(self->profile_velocity);
        (void)memcpy(buf, &pv_le, sizeof(pv_le));
        size = 4U;
        break;
    }

    case 0x6083U: /* 轮廓加速度 */
    {
        uint32_t pa_le = CPU_TO_LE32(self->profile_accel);
        (void)memcpy(buf, &pa_le, sizeof(pa_le));
        size = 4U;
        break;
    }

    case 0x6084U: /* 轮廓减速度 */
    {
        uint32_t pd_le = CPU_TO_LE32(self->profile_decel);
        (void)memcpy(buf, &pd_le, sizeof(pd_le));
        size = 4U;
        break;
    }

    case 0x6085U: /* 快速停止减速度 */
    {
        uint32_t qs_le = CPU_TO_LE32(self->quick_stop_decel);
        (void)memcpy(buf, &qs_le, sizeof(qs_le));
        size = 4U;
        break;
    }

    case 0x6098U: /* 回零方式 */
        buf[0] = (uint8_t)self->homing_method;
        size = 1U;
        break;

    case 0x60FFU: /* 目标速度 */
    {
        int32_t tv_le = (int32_t)CPU_TO_LE32((uint32_t)self->target_velocity);
        (void)memcpy(buf, &tv_le, sizeof(tv_le));
        size = 4U;
        break;
    }

    case 0x6502U: /* 支持的驱动模式 */
    {
        uint32_t sm_le = CPU_TO_LE32(self->supported_modes);
        (void)memcpy(buf, &sm_le, sizeof(sm_le));
        size = 4U;
        break;
    }

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }

    if (req->offset > size)
    {
        return CANOPEN_ABORT_LENGTH_HIGH;
    }
    remaining = size - req->offset;
    length = remaining < req->read.capacity ? remaining : req->read.capacity;
    if (length > 0U)
    {
        (void)memcpy(req->read.data, &buf[req->offset], length);
    }
    req->read.length = length;
    req->read.first  = req->offset == 0U;
    req->read.last   = length == remaining;
    return CANOPEN_ABORT_NONE;
}

/// @brief 处理 CiA-402 对象的 OD WRITE。
static canopen_abort_code_t _canopen_402_od_write(
    struct canopen_402 *self, struct canopen_od_request *req)
{
    switch (req->index)
    {
    case 0x6040U: /* 控制字 */
    {
        uint16_t cw;
        if (req->write.length != 2U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        (void)memcpy(&cw, req->write.data, sizeof(cw));
        cw = LE16_TO_CPU(cw);
        self->controlword = cw;
        _canopen_402_state_machine(self);
        return CANOPEN_ABORT_NONE;
    }

    case 0x6060U: /* 运行模式 */
    {
        if (req->write.length != 1U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        self->mode = *(const uint8_t *)req->write.data;
        return CANOPEN_ABORT_NONE;
    }

    case 0x607AU: /* 目标位置 */
    {
        int32_t tpos;
        if (req->write.length != 4U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        (void)memcpy(&tpos, req->write.data, sizeof(tpos));
        tpos = (int32_t)LE32_TO_CPU((uint32_t)tpos);
        self->target_position = tpos;
        return CANOPEN_ABORT_NONE;
    }

    case 0x6081U: /* 轮廓速度 */
    {
        uint32_t pv;
        if (req->write.length != 4U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        (void)memcpy(&pv, req->write.data, sizeof(pv));
        self->profile_velocity = LE32_TO_CPU(pv);
        return CANOPEN_ABORT_NONE;
    }

    case 0x6083U: /* 轮廓加速度 */
    {
        uint32_t pa;
        if (req->write.length != 4U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        (void)memcpy(&pa, req->write.data, sizeof(pa));
        self->profile_accel = LE32_TO_CPU(pa);
        return CANOPEN_ABORT_NONE;
    }

    case 0x6084U: /* 轮廓减速度 */
    {
        uint32_t pd;
        if (req->write.length != 4U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        (void)memcpy(&pd, req->write.data, sizeof(pd));
        self->profile_decel = LE32_TO_CPU(pd);
        return CANOPEN_ABORT_NONE;
    }

    case 0x6085U: /* 快速停止减速度 */
    {
        uint32_t qs;
        if (req->write.length != 4U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        (void)memcpy(&qs, req->write.data, sizeof(qs));
        self->quick_stop_decel = LE32_TO_CPU(qs);
        return CANOPEN_ABORT_NONE;
    }

    case 0x6098U: /* 回零方式 */
    {
        if (req->write.length != 1U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        self->homing_method = *(const int8_t *)req->write.data;
        return CANOPEN_ABORT_NONE;
    }

    case 0x60FFU: /* 目标速度 */
    {
        int32_t tv;
        if (req->write.length != 4U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        (void)memcpy(&tv, req->write.data, sizeof(tv));
        tv = (int32_t)LE32_TO_CPU((uint32_t)tv);
        self->target_velocity = tv;
        return CANOPEN_ABORT_NONE;
    }

    case 0x6071U: /* 目标转矩 */
    {
        uint16_t torq;
        if (req->write.length != 2U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        (void)memcpy(&torq, req->write.data, sizeof(torq));
        self->target_torque = (int16_t)LE16_TO_CPU(torq);
        return CANOPEN_ABORT_NONE;
    }

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

/* ---- 公开 API ---- */

void canopen_402_init(struct canopen_402 *self, uint32_t supported_modes)
{
    if (self == NULL)
    {
        return;
    }
    (void)memset(self, 0, sizeof(*self));
    self->state           = CANOPEN_402_SWITCH_ON_DISABLED;
    self->mode            = 0U;
    self->supported_modes = supported_modes;
    /* 确保控制字初始时 Quick Stop 处于激活状态 */
    self->controlword = CANOPEN_402_CW_QUICK_STOP | CANOPEN_402_CW_ENABLE_VOLTAGE;
}

canopen_abort_code_t canopen_402_od(struct canopen_402 *self,
                                    struct canopen_od_request *req)
{
    if (self == NULL || req == NULL)
    {
        return CANOPEN_ABORT_GENERAL;
    }

    if (req->operation == CANOPEN_OD_QUERY)
    {
        return _canopen_402_od_query(self, req);
    }
    if (req->operation == CANOPEN_OD_READ)
    {
        return _canopen_402_od_read(self, req);
    }
    if (req->operation == CANOPEN_OD_WRITE)
    {
        return _canopen_402_od_write(self, req);
    }
    return CANOPEN_ABORT_NOT_EXIST;
}

uint16_t canopen_402_statusword_get(const struct canopen_402 *self)
{
    if (self == NULL)
    {
        return 0U;
    }
    return _canopen_402_statusword_build(self);
}

canopen_402_state_t canopen_402_state_get(const struct canopen_402 *self)
{
    if (self == NULL)
    {
        return CANOPEN_402_NOT_READY_TO_SWITCH_ON;
    }
    return self->state;
}

void canopen_402_position_update(struct canopen_402 *self,
                                 int32_t position, int32_t velocity)
{
    if (self == NULL)
    {
        return;
    }
    self->actual_position = position;
    self->actual_velocity = velocity;
}

void canopen_402_fault_set(struct canopen_402 *self, uint16_t code)
{
    if (self == NULL)
    {
        return;
    }
    self->fault      = true;
    self->fault_code = code;
}

void canopen_402_fault_clear(struct canopen_402 *self)
{
    if (self == NULL)
    {
        return;
    }
    self->fault      = false;
    self->fault_code = 0U;
}

#else
typedef int _canopen_dummy_402_t;
#endif /* CANOPEN_ENABLE_402 */
