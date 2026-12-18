/// @file  canopen_master_305.c
/// @brief 经典 CANopen CiA-305 LSS 管理器实现。
#include "canopen_master_305.h"

#if CANOPEN_ENABLE_305

#include "canopen.h"

#include "../base/base.h"

#include <string.h>

#define CANOPEN_LSS_DATA_LENGTH 8U

/// @brief 在 LSS 主站→从站 COB-ID 上初始化一帧 LSS 报文。
static void _canopen_lss_master_frame_init(struct canopen_frame *out,
                                           uint8_t cmd)
{
    if (out == NULL)
    {
        return;
    }
    out->id  = CANOPEN_LSS_COB_ID_RX;
    out->ide = 0U;
    out->rtr = 0U;
    out->dlc = CANOPEN_LSS_DATA_LENGTH;
    (void)memset(out->payload.bytes, 0, CANOPEN_LSS_DATA_LENGTH);
    out->payload.bytes[0] = cmd;
}

void canopen_lss_master_switch_global(bool enter_lss,
                                      struct canopen_frame *out)
{
    _canopen_lss_master_frame_init(
        out, CANOPEN_LSS_CMD_SWITCH_MODE_GLOBAL);
    if (out != NULL)
    {
        out->payload.bytes[1] = enter_lss ? 1U : 0U;
    }
}

void canopen_lss_master_switch_selective(uint32_t vendor, uint32_t product,
                                         uint32_t revision, uint32_t serial,
                                         uint8_t step,
                                         struct canopen_frame *out)
{
    uint8_t  cmd;
    uint32_t value;

    switch (step)
    {
    case 0U: cmd = CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_VENDOR;  value = vendor;   break;
    case 1U: cmd = CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_PRODUCT;  value = product;  break;
    case 2U: cmd = CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_REVISION; value = revision; break;
    case 3U: cmd = CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_SERIAL;   value = serial;   break;
    default: return;
    }
    _canopen_lss_master_frame_init(out, cmd);
    if (out != NULL)
    {
        uint32_t value_le = CPU_TO_LE32(value);
        (void)memcpy(&out->payload.bytes[1], &value_le, sizeof(value_le));
    }
}

void canopen_lss_master_configure_node_id(uint8_t node_id,
                                          struct canopen_frame *out)
{
    _canopen_lss_master_frame_init(
        out, CANOPEN_LSS_CMD_CONFIGURE_NODE_ID);
    if (out != NULL)
    {
        out->payload.bytes[1] = node_id;
    }
}

void canopen_lss_master_configure_bit_timing(uint8_t table_index,
                                             struct canopen_frame *out)
{
    _canopen_lss_master_frame_init(
        out, CANOPEN_LSS_CMD_CONFIGURE_BIT_TIMING);
    if (out != NULL)
    {
        out->payload.bytes[1] = 0U;
        out->payload.bytes[2] = table_index;
    }
}

void canopen_lss_master_activate_bit_timing(uint16_t delay_ms,
                                            struct canopen_frame *out)
{
    _canopen_lss_master_frame_init(
        out, CANOPEN_LSS_CMD_ACTIVATE_BIT_TIMING);
    if (out != NULL)
    {
        uint16_t delay_le = CPU_TO_LE16(delay_ms);
        (void)memcpy(&out->payload.bytes[1], &delay_le, sizeof(delay_le));
    }
}

void canopen_lss_master_store_configuration(struct canopen_frame *out)
{
    _canopen_lss_master_frame_init(
        out, CANOPEN_LSS_CMD_STORE_CONFIGURATION);
}

void canopen_lss_master_inquire_node_id(struct canopen_frame *out)
{
    _canopen_lss_master_frame_init(
        out, CANOPEN_LSS_CMD_INQUIRE_NODE_ID);
}

void canopen_lss_master_identify_start(struct canopen_frame *out)
{
    _canopen_lss_master_frame_init(
        out, CANOPEN_LSS_CMD_IDENTIFY_REMOTE_SLAVE);
}

void canopen_lss_master_identify_stop(struct canopen_frame *out)
{
    _canopen_lss_master_frame_init(
        out, CANOPEN_LSS_CMD_IDENTIFY_REMOTE_SLAVE_STOP);
}

/// @brief 构造一个模拟的 Identify LSS Slave 响应（0x7E4）或查询（0x7E5）。
/// @note LSS 地址比较由调用方负责；
///       本函数只根据匹配结果构造响应帧。
void canopen_lss_master_identify_slave(uint32_t vendor, uint32_t product,
                                       uint32_t revision, uint32_t serial,
                                       bool match, struct canopen_frame *out)
{
    (void)vendor;
    (void)product;
    (void)revision;
    (void)serial;
    if (out == NULL)
    {
        return;
    }
    if (match)
    {
        /* 在 0x7E4 上构造从站形式的响应帧。 */
        out->id  = CANOPEN_LSS_COB_ID_TX;
        out->ide = 0U;
        out->rtr = 0U;
        out->dlc = CANOPEN_LSS_DATA_LENGTH;
        (void)memset(out->payload.bytes, 0, CANOPEN_LSS_DATA_LENGTH);
        out->payload.bytes[0] = CANOPEN_LSS_CMD_IDENTIFY_LSS_SLAVE;
        /* 字节 1 = 0 表示确认匹配。 */
    }
    else
    {
        /* 在 0x7E5 上构造主站查询 —— 字节 1 = 0（vendor 字段），
           字节 2-5 = vendor_id LE32。 */
        uint32_t vendor_le = CPU_TO_LE32(vendor);
        _canopen_lss_master_frame_init(
            out, CANOPEN_LSS_CMD_IDENTIFY_LSS_SLAVE);
        out->payload.bytes[1] = 0U;
        (void)memcpy(&out->payload.bytes[2], &vendor_le, sizeof(vendor_le));
    }
}

#else
typedef int _canopen_dummy_305_t;
#endif /* CANOPEN_ENABLE_305 */
