/// @file  canopen_slave_305.c
/// @brief 经典 CANopen CiA-305 LSS 受控设备实现。
#include "canopen_slave_305.h"

#if CANOPEN_ENABLE_305

#include "canopen.h"

#include "../base/base.h"

#include <string.h>

#define CANOPEN_LSS_DATA_LENGTH 8U

/// @brief 将一个 LSS 地址分量与本从站进行比较。
/// @param self [in] 比较期间借用的实例。
/// @param field [in] 标识分量编号，0..3。
/// @param value [in] 以 CPU 字节序表示的已接收标识值。
/// @return 所选标识分量匹配时返回 true。
static bool _canopen_lss_slave_field_match(
    const struct canopen_lss_slave *self, uint8_t field, uint32_t value)
{
    switch (field)
    {
    case 0U: return value == self->vendor_id;
    case 1U: return value == self->product_code;
    case 2U: return value == self->revision_number;
    case 3U: return value == self->serial_number;
    default: return false;
    }
}

error_t canopen_lss_slave_init_config(
    struct canopen_lss_slave *self, const struct canopen_lss_slave_config *config)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(config != NULL, EINVAL);

    if ((config->node_id == 0U) ||
        ((config->node_id > 127U) && (config->node_id != 255U)))
    {
        return EINVAL;
    }
    (void)memset(self, 0, sizeof(*self));
    self->config = *config;
    self->node_id = config->node_id;
    self->vendor_id = config->vendor_id;
    self->product_code = config->product_code;
    self->revision_number = config->revision_number;
    self->serial_number = config->serial_number;
    self->on_store = config->on_store;
    return 0;
}

void canopen_lss_slave_init(struct canopen_lss_slave *self,
                            uint8_t node_id, uint32_t vendor_id,
                            uint32_t product_code, uint32_t revision_number,
                            uint32_t serial_number, void (*on_store)(void))
{
    if (self == NULL)
    {
        return;
    }
    const struct canopen_lss_slave_config config = {
        .node_id = node_id,
        .vendor_id = vendor_id,
        .product_code = product_code,
        .revision_number = revision_number,
        .serial_number = serial_number,
        .on_store = on_store,
        .on_set_baudrate = NULL,
    };
    (void)canopen_lss_slave_init_config(self, &config);
}

bool _canopen_lss_slave_recv(struct canopen_lss_slave *self,
                             const struct canopen_frame *frame)
{
    if (self == NULL || frame == NULL)
    {
        return false;
    }
    if (frame->ide != 0U || frame->id != CANOPEN_LSS_COB_ID_RX ||
        frame->rtr != 0U || frame->dlc != CANOPEN_LSS_DATA_LENGTH)
    {
        return false;
    }

    uint8_t cmd = frame->payload.bytes[0];
    bool consumed = true;

    /* 两个激活延时都是静默区间。 */
    if (self->pending_baud)
    {
        return true;
    }

    switch (cmd)
    {
    case CANOPEN_LSS_CMD_SWITCH_MODE_GLOBAL:
    {
        /* 字节 1：0 = 退出配置模式，1 = 进入配置模式 */
        uint8_t mode = frame->payload.bytes[1];
        if (mode <= 1U)
        {
            self->selection_step = 0U;
        }
        if (mode == 0U)
        {
            self->lss_mode  = false;
            self->selected  = false;
            self->identify  = false;
            self->pending_baud = false;
            self->elapsed_us = 0U;
            self->response_pending = false;
        }
        else if (mode == 1U)
        {
            self->lss_mode  = true;
            self->selected  = false;
            self->elapsed_us = 0U;
            self->response_pending = false;
        }
        break;
    }
    case CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_VENDOR:
    case CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_PRODUCT:
    case CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_REVISION:
    case CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_SERIAL:
    {
        uint8_t field = cmd - CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_VENDOR;
        uint32_t value;
        (void)memcpy(&value, &frame->payload.bytes[1], sizeof(value));
        value = LE32_TO_CPU(value);

        if (field == 0U)
        {
            self->selection_step = 0U;
            self->selected = false;
            self->lss_mode = false;
        }
        if ((field != self->selection_step) ||
            !_canopen_lss_slave_field_match(self, field, value))
        {
            self->selection_step = 0U;
            self->selected = false;
            self->lss_mode = false;
            break;
        }
        self->selection_step++;
        if (field == 3U)
        {
            self->selected = true;
            self->lss_mode = true;
            self->selection_step = 0U;
        }
        break;
    }
    case CANOPEN_LSS_CMD_CONFIGURE_NODE_ID:
    {
        if (!self->lss_mode)
        {
            break;
        }
        uint8_t new_id = frame->payload.bytes[1];
        if (new_id >= 1U && new_id <= 127U)
        {
            self->node_id = new_id;
        }
        break;
    }
    case CANOPEN_LSS_CMD_CONFIGURE_BIT_TIMING:
    {
        if (!self->lss_mode)
        {
            break;
        }
        uint8_t index = frame->payload.bytes[2];
        self->response_pending = true;
        self->response_cmd = CANOPEN_LSS_CMD_CONFIGURE_BIT_TIMING;
        self->response_data = 1U;
        if ((frame->payload.bytes[1] == 0U) &&
            (index <= 8U) && (index != 5U))
        {
            self->pending_baud_index  = index;
            /* Configure 只选择新的位时序。延迟执行的
               操作由下方的 ACTIVATE BIT TIMING 触发。 */
            self->pending_baud        = false;
            self->pending_baud_delay_ms = 0U;
            self->elapsed_us           = 0U;
            self->baud_configured = true;
            self->baud_state = CANOPEN_LSS_BAUD_IDLE;
            self->baud_result = 0;
            self->response_data = 0U;
        }
        break;
    }
    case CANOPEN_LSS_CMD_ACTIVATE_BIT_TIMING:
    {
        uint16_t delay_ms;
        (void)memcpy(&delay_ms, &frame->payload.bytes[1], sizeof(delay_ms));
        delay_ms = LE16_TO_CPU(delay_ms);
        if (self->lss_mode && self->baud_configured)
        {
            self->pending_baud_delay_ms = delay_ms;
            self->elapsed_us            = 0U;
            self->pending_baud           = true;
            self->baud_state = CANOPEN_LSS_BAUD_WAIT;
            self->baud_result = 0;
            self->response_pending = false;
        }
        break;
    }
    case CANOPEN_LSS_CMD_STORE_CONFIGURATION:
    {
        if (!self->lss_mode)
        {
            break;
        }
        if (self->on_store != NULL)
        {
            self->on_store();
        }
        break;
    }
    case CANOPEN_LSS_CMD_INQUIRE_NODE_ID:
    {
        if (!self->lss_mode)
        {
            break;
        }
        /* 响应：命令字 0x5E，字节 1 = node_id */
        self->response_pending = true;
        self->response_cmd     = CANOPEN_LSS_CMD_INQUIRE_NODE_ID;
        self->response_data    = self->node_id;
        break;
    }
    case CANOPEN_LSS_CMD_IDENTIFY_REMOTE_SLAVE:
    {
        if (!self->selected)
        {
            break;
        }
        self->identify = true;
        break;
    }
    case CANOPEN_LSS_CMD_IDENTIFY_REMOTE_SLAVE_STOP:
    {
        self->identify = false;
        break;
    }
    case CANOPEN_LSS_CMD_IDENTIFY_LSS_SLAVE:
    {
        if (!self->lss_mode)
        {
            break;
        }
        /* 字节 1：LSS 子字段（0=vendor，1=product，2=revision，3=serial）
           字节 2-5：字段值（LE32） */
        uint8_t  field = frame->payload.bytes[1];
        uint32_t value;
        (void)memcpy(&value, &frame->payload.bytes[2], sizeof(value));
        value = LE32_TO_CPU(value);

        if (_canopen_lss_slave_field_match(self, field, value))
        {
            /* 以命令字 0x46、字节 1 = 0（匹配）应答 */
            self->response_pending = true;
            self->response_cmd     = CANOPEN_LSS_CMD_IDENTIFY_LSS_SLAVE;
            self->response_data    = 0U;
        }
        break;
    }
    default:
        consumed = false;
        break;
    }

    return consumed;
}

bool _canopen_lss_slave_send(struct canopen_lss_slave *self,
                             struct canopen_frame *frame)
{
    if (self == NULL || frame == NULL || !self->response_pending ||
        self->pending_baud)
    {
        return false;
    }

    frame->id  = CANOPEN_LSS_COB_ID_TX;
    frame->ide = 0U;
    frame->rtr = 0U;
    frame->dlc = CANOPEN_LSS_DATA_LENGTH;
    (void)memset(frame->payload.bytes, 0, CANOPEN_LSS_DATA_LENGTH);
    frame->payload.bytes[0] = self->response_cmd;

    frame->payload.bytes[1] = (uint8_t)self->response_data;

    self->response_pending = false;
    return true;
}

void _canopen_lss_slave_poll(struct canopen_lss_slave *self,
                             uint32_t elapsed_us)
{
    if (self == NULL)
    {
        return;
    }
    if (!self->pending_baud)
    {
        return;
    }

    uint32_t delay_us = self->pending_baud_delay_ms * 1000UL;
    self->elapsed_us = _canopen_elapsed_add(self->elapsed_us, elapsed_us);
    if (self->elapsed_us < delay_us)
    {
        return;
    }
    self->elapsed_us = 0U;
    if (self->baud_state == CANOPEN_LSS_BAUD_WAIT)
    {
        self->baud_state = CANOPEN_LSS_BAUD_SETTLE;
        self->baud_result = -ENOSYS;
        if (self->config.on_set_baudrate != NULL)
        {
            self->baud_result = self->config.on_set_baudrate(
                self, self->pending_baud_index);
        }
        if (self->baud_result != 0)
        {
            self->baud_state = CANOPEN_LSS_BAUD_FAILED;
            self->pending_baud = false;
            return;
        }
        /* 此前累计的时间无法满足切换后的延时要求。 */
        if (delay_us != 0U)
        {
            return;
        }
    }
    if (self->baud_state == CANOPEN_LSS_BAUD_SETTLE)
    {
        self->baud_state = CANOPEN_LSS_BAUD_COMPLETE;
        self->pending_baud = false;
    }
}

/* ---- 公开 API 包装函数 ---- */

bool canopen_lss_slave_recv(struct canopen_lss_slave *self,
                            struct canopen_frame *frame)
{
    return _canopen_lss_slave_recv(self, frame);
}

bool canopen_lss_slave_send(struct canopen_lss_slave *self,
                            struct canopen_frame *frame)
{
    return _canopen_lss_slave_send(self, frame);
}

void canopen_lss_slave_poll(struct canopen_lss_slave *self,
                            uint32_t elapsed_us)
{
    _canopen_lss_slave_poll(self, elapsed_us);
}

bool canopen_lss_slave_identify_get(const struct canopen_lss_slave *self)
{
    if (self == NULL)
    {
        return false;
    }
    return self->identify;
}

#else
typedef int _canopen_dummy_305_t;
#endif /* CANOPEN_ENABLE_305 */
