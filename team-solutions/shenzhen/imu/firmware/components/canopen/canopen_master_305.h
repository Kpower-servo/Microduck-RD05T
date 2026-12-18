/// @file  canopen_master_305.h
/// @brief 经典 CANopen CiA-305 LSS 管理器接口。
#ifndef _CANOPEN_MASTER_305_H_
#define _CANOPEN_MASTER_305_H_

#include "canopen_config.h"

#ifdef __cplusplus
extern "C"
{
#endif

#if CANOPEN_ENABLE_305

#include "canopen_define.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// @brief 构造一帧 Switch Mode Global LSS 报文。
/// @param enter_lss [in] 传 true 进入配置模式，传 false 退出配置模式。
/// @param out [out] 目标帧，填入 COB-ID 0x7E5 与负载。
void canopen_lss_master_switch_global(bool enter_lss,
                                      struct canopen_frame *out);

/// @brief 为指定地址字段构造一帧 Switch Mode Selective LSS 报文。
/// @param vendor [in] 目标 LSS 地址中的 Vendor-ID 分量。
/// @param product [in] 目标 LSS 地址中的 Product-Code 分量。
/// @param revision [in] 目标 LSS 地址中的 Revision-Number 分量。
/// @param serial [in] 目标 LSS 地址中的 Serial-Number 分量。
/// @param step [in] 选择步骤（0=vendor，1=product，2=revision，3=serial）。
/// @param out [out] 目标帧，填入 COB-ID 0x7E5 与负载。
void canopen_lss_master_switch_selective(uint32_t vendor, uint32_t product,
                                         uint32_t revision, uint32_t serial,
                                         uint8_t step,
                                         struct canopen_frame *out);

/// @brief 构造一帧 Configure Node-ID LSS 报文。
/// @param node_id [in] 新的 node-ID（1..127）；0 表示"未使用"。
/// @param out [out] 目标帧，填入 COB-ID 0x7E5 与负载。
void canopen_lss_master_configure_node_id(uint8_t node_id,
                                          struct canopen_frame *out);

/// @brief 构造一帧 Configure Bit Timing LSS 报文。
/// @param table_index [in] 标准波特率表索引：0..4 或 6..8。
///        该帧在字节 1 中选择标准表，在字节 2 中给出索引。
/// @param out [out] 目标帧，填入 COB-ID 0x7E5 与负载。
void canopen_lss_master_configure_bit_timing(uint8_t table_index,
                                             struct canopen_frame *out);

/// @brief 构造一帧 Activate Bit Timing LSS 报文。
/// @param delay_ms [in] 切换延时，单位毫秒（uint16 LE）。
/// @param out [out] 目标帧，填入 COB-ID 0x7E5 与负载。
void canopen_lss_master_activate_bit_timing(uint16_t delay_ms,
                                            struct canopen_frame *out);

/// @brief 构造一帧 Store Configuration LSS 报文。
/// @param out [out] 目标帧，填入 COB-ID 0x7E5 与负载。
void canopen_lss_master_store_configuration(struct canopen_frame *out);

/// @brief 构造一帧 Inquire Node-ID LSS 报文。
/// @param out [out] 目标帧，填入 COB-ID 0x7E5 与负载。
void canopen_lss_master_inquire_node_id(struct canopen_frame *out);

/// @brief 构造一帧 Identify Remote Slave（启动）LSS 报文。
/// @param out [out] 目标帧，填入 COB-ID 0x7E5 与负载。
void canopen_lss_master_identify_start(struct canopen_frame *out);

/// @brief 构造一帧 Identify Remote Slave（停止）LSS 报文。
/// @param out [out] 目标帧，填入 COB-ID 0x7E5 与负载。
void canopen_lss_master_identify_stop(struct canopen_frame *out);

/// @brief 为某个地址分量构造一帧 Identify LSS Slave 报文。
/// @param vendor [in] 查询中发送的 Vendor-ID。
/// @param product [in] 查询中发送的 Product-Code。
/// @param revision [in] 查询中发送的 Revision-Number。
/// @param serial [in] 查询中发送的 Serial-Number。
/// @param match [in] 传 true 表示肯定确认（字节 1 = 0）；
///                  传 false 表示不匹配查询。
/// @param out [out] 目标帧；肯定确认使用 COB-ID 0x7E4，
///        查询使用 COB-ID 0x7E5，并填入相应的负载。
void canopen_lss_master_identify_slave(uint32_t vendor, uint32_t product,
                                       uint32_t revision, uint32_t serial,
                                       bool match, struct canopen_frame *out);

#endif /* CANOPEN_ENABLE_305 */

#ifdef __cplusplus
}
#endif

#endif /* _CANOPEN_MASTER_305_H_ */
