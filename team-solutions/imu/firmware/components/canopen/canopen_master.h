/// @file  canopen_master.h
/// @brief 经典 CANopen CiA-301 管理器接口。
#ifndef _CANOPEN_MASTER_H_
#define _CANOPEN_MASTER_H_

#include "canopen_define.h"

#ifdef CANOPEN_ENABLE_305
#include "canopen_master_305.h"
#endif

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化一个 CANopen 管理器实例。
/// @param self [out] 由调用方拥有的任意存储空间，在实例存活期间保持有效。
/// @param config [in] 独立配置，同步消费；借用的表在实例存活期间保持有效。
/// @return 成功返回 0，配置无效返回 EINVAL。
error_t canopen_master_init(canopen_master_t self,
                            const struct canopen_master_config *config);

/// @brief 分配并初始化一个 CANopen 管理器实例。
/// @param config [in] 独立配置，生命周期约定与 canopen_master_init() 相同。
/// @return 返回已分配的实例；配置无效或分配失败时返回 NULL。
canopen_master_t canopen_master_create(
    const struct canopen_master_config *config);

/// @brief 销毁一个动态分配的管理器实例。
/// @param self [in,out] 由 canopen_master_create() 返回的唯一所有权句柄；成功时置为 NULL。
/// @return 成功返回 0，句柄为空返回 EINVAL。
error_t canopen_master_delete(canopen_master_t *self);

/// @brief 为管理器处理一帧已接收的 CAN 帧。
/// @param self [in,out] 已初始化的管理器实例。
/// @param frame [in] 借用的帧，仅在本次调用期间有效。
/// @return 接受或忽略时返回 0，报文封装无效返回 EINVAL，未初始化返回 ENODEV。
error_t canopen_master_recv(canopen_master_t self,
                            const struct canopen_frame *frame);

/// @brief 推进管理器定时器、SDO 事务与节点监控。
/// @details 错过的 SYNC 周期会合并为一次发送，同时保留周期余量。
/// 新的 SYNC 窗口从发送回调处开始。
/// @param self [in,out] 已初始化的管理器实例。
/// @param elapsed_us [in] 自上次调用以来经过的微秒数。
/// @return 成功返回 0，实例为空返回 EINVAL，未初始化返回 ENODEV。
error_t canopen_master_poll(canopen_master_t self, uint32_t elapsed_us);

/// @brief 处理底层 CAN 控制器报告的一次 bus-off 事件。
/// @details 所有活动的 SDO 客户端事务均以 ENODEV 结束，且不发送 SDO Abort。该对象保持初始化状态，可在底层 CAN 恢复后复用。
/// @param self [in,out] 已初始化的管理器实例；在确认 bus-off 后调用一次。
/// @return 释放活动 SDO 事务后返回 0，实例为空返回 EINVAL，未初始化返回 ENODEV。
error_t canopen_master_on_busoff(canopen_master_t self);

/// @brief 发送一条广播或指定节点的 NMT 命令。
/// @param self [in,out] 已初始化的管理器实例。
/// @param node_id [in] 目标 node-ID，取值 1 至 127；0 表示广播。
/// @param command [in] 标准 NMT 命令。
/// @return 成功返回 0，输入无效返回 EINVAL，不可用返回 ENODEV。
error_t canopen_master_nmt_send(canopen_master_t self, uint8_t node_id,
                                canopen_nmt_command_t command);

/// @brief 启动一次异步 SDO 上传。
/// @param self [in,out] 已初始化的管理器实例。
/// @param transfer [in] 同步消费的请求描述符；目标数据在完成之前保持有效。
/// @return 已启动返回 0，通道被占用返回 EBUSY，输入无效返回 EINVAL，不可用返回 ENODEV。
error_t canopen_master_sdo_upload(
    canopen_master_t self, const struct canopen_sdo_transfer *transfer);

/// @brief 启动一次异步 SDO 下载。
/// @param self [in,out] 已初始化的管理器实例。
/// @param transfer [in] 同步消费的请求描述符；源数据在完成之前保持有效。
/// @return 已启动返回 0，通道被占用返回 EBUSY，输入无效返回 EINVAL，不可用返回 ENODEV。
error_t canopen_master_sdo_download(
    canopen_master_t self, const struct canopen_sdo_transfer *transfer);

/// @brief 中止一个活动的本地 SDO 客户端事务。
/// @param self [in,out] 已初始化的管理器实例。
/// @param channel [in] 从 0 开始的已配置 SDO 客户端通道编号。
/// @param code [in] 发送给服务端的 SDO 中止码。
/// @return 成功返回 0，输入无效返回 EINVAL，通道空闲返回 ENOENT，不可用返回 ENODEV。
error_t canopen_master_sdo_abort(canopen_master_t self, uint8_t channel,
                                 canopen_abort_code_t code);

/// @brief 请求发送一个已配置的 RPDO。
/// @param self [in,out] 已初始化的管理器实例。
/// @param pdo_number [in] 从 1 开始的 RPDO 编号。
/// @return 成功返回 0，编号无效返回 EINVAL，不可用返回 ENODEV，或返回钩子错误码。
error_t canopen_master_rpdo_request(canopen_master_t self,
                                    uint16_t pdo_number);

/// @brief 发出一个已配置的管理器 SYNC 对象。
/// @param self [in,out] 已初始化的管理器实例。
/// @return 成功返回 0，配置无效返回 EINVAL，不可用返回 ENODEV。
error_t canopen_master_sync_send(canopen_master_t self);

/// @brief 发出一个已配置的管理器 TIME 对象。
/// @param self [in,out] 已初始化的管理器实例。
/// @param timestamp_ms [in] 自 1984-01-01 00:00:00 UTC 起的毫秒数。
/// @return 成功返回 0，时间戳越界返回 EINVAL，不可用返回 ENODEV。
error_t canopen_master_time_send(canopen_master_t self,
                                 uint64_t timestamp_ms);

/// @brief 查询一个管理器心跳或 guarding 消费者状态。
/// @param self [in] 已初始化的管理器实例。
/// @param node_id [in] 远端 node-ID，取值 1 至 127。
/// @param state [out] 当前远端节点状态。
/// @return 已配置并成功拷贝时返回 true；否则返回 false。
bool canopen_master_node_state_get(canopen_master_t self, uint8_t node_id,
                                   struct canopen_remote_node_state *state);

#ifdef __cplusplus
}
#endif

#endif /* _CANOPEN_MASTER_H_ */
