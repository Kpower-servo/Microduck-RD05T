/// @file  canopen_slave.h
/// @brief 经典 CANopen CiA-301 受控设备接口。
#ifndef _CANOPEN_SLAVE_H_
#define _CANOPEN_SLAVE_H_

#include "canopen_define.h"

#ifdef CANOPEN_ENABLE_305
#include "canopen_slave_305.h"
#endif

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化一个 CANopen 受控设备实例。
/// @param self [out] 由调用方拥有的任意存储空间，在实例存活期间保持有效。
/// @param config [in] 独立配置，同步消费；借用的字符串与表在实例存活期间保持有效。
/// @return 成功返回 0，配置无效返回 EINVAL。
error_t canopen_slave_init(canopen_slave_t self,
                           const struct canopen_slave_config *config);

/// @brief 分配并初始化一个 CANopen 受控设备实例。
/// @param config [in] 独立配置，生命周期约定与 canopen_slave_init() 相同。
/// @return 返回已分配的实例；配置无效或分配失败时返回 NULL。
canopen_slave_t canopen_slave_create(
    const struct canopen_slave_config *config);

/// @brief 销毁一个动态分配的受控设备实例。
/// @param self [in,out] 由 canopen_slave_create() 返回的唯一所有权句柄；成功时置为 NULL。
/// @return 成功返回 0，句柄为空返回 EINVAL。
error_t canopen_slave_delete(canopen_slave_t *self);

/// @brief 为受控设备处理一帧已接收的 CAN 帧。
/// @param self [in,out] 已初始化的受控设备实例。
/// @param frame [in] 借用的帧，仅在本次调用期间有效。
/// @return 接受或忽略时返回 0，报文封装无效返回 EINVAL，未初始化返回 ENODEV。
error_t canopen_slave_recv(canopen_slave_t self,
                           const struct canopen_frame *frame);

/// @brief 推进受控设备定时器与已调度的协议动作。
/// @details 错过的 SYNC 周期会合并，同时保留周期余量；
/// 每个新窗口从发送时刻开始。零步长同样可用于服务待处理事件。
/// 在 LSS 激活期间，即使总线静默，安全看门狗仍继续运行。
/// @param self [in,out] 已初始化的受控设备实例。
/// @param elapsed_us [in] 自上次调用以来经过的微秒数。
/// @return 成功返回 0，实例为空返回 EINVAL，未初始化返回 ENODEV。
error_t canopen_slave_poll(canopen_slave_t self, uint32_t elapsed_us);

/// @brief 处理底层 CAN 控制器报告的一次 bus-off 事件。
/// @details 在应用 0x1029:01 之前先释放活动的 SDO 与待处理的 PDO 状态。该对象保持初始化状态，可在底层 CAN 恢复后复用。
/// @param self [in,out] 已初始化的受控设备实例；在确认 bus-off 后调用一次。
/// @return 应用通信错误行为后返回 0，实例为空返回 EINVAL，未初始化返回 ENODEV。
error_t canopen_slave_on_busoff(canopen_slave_t self);

/// @brief 通过与 SDO、PDO 相同的对象字典路径读取一个本地对象。
/// @param self [in,out] 已初始化的受控设备实例。
/// @param index [in] 对象字典索引。
/// @param subindex [in] 对象字典子索引。
/// @param data [out] 由调用方拥有的目标缓冲区。
/// @param len [in,out] 输入为目标容量，成功时为实际传输长度。
/// @return 成功返回 0，输入无效返回 EINVAL，对象不存在返回 ENOENT，或返回访问错误。
error_t canopen_slave_od_read(canopen_slave_t self, uint16_t index,
                              uint8_t subindex, void *data, uint32_t *len);

/// @brief 通过与 SDO、PDO 相同的对象字典路径写入一个本地对象。
/// @param self [in,out] 已初始化的受控设备实例。
/// @param index [in] 对象字典索引。
/// @param subindex [in] 对象字典子索引。
/// @param data [in] 同步消费的源字节。
/// @param len [in] 源数据的确切字节长度。
/// @return 成功返回 0，输入无效返回 EINVAL，对象不存在返回 ENOENT，或返回访问错误。
error_t canopen_slave_od_write(canopen_slave_t self, uint16_t index,
                               uint8_t subindex, const void *data,
                               uint32_t len);

/// @brief 获取当前受控设备的 NMT 状态。
/// @param self [in] 受控设备实例。
/// @return 当前 NMT 状态；不可用时返回 INITIALIZING。
canopen_nmt_state_t canopen_slave_nmt_state_get(canopen_slave_t self);

/// @brief 请求发送一个已配置的 TPDO。
/// @param self [in,out] 已初始化的受控设备实例。
/// @param pdo_number [in] 从 1 开始的 TPDO 编号。
/// @return 成功返回 0，编号无效返回 EINVAL，不可用返回 ENODEV，处于 Operational 以外状态返回 EPERM，或返回钩子错误码。
error_t canopen_slave_tpdo_request(canopen_slave_t self,
                                   uint16_t pdo_number);

/// @brief 上报一次本地紧急状况，并发出或延后对应的 EMCY。
/// @param self [in,out] 已初始化的受控设备实例。
/// @param emcy [in] 同步消费的紧急负载。
/// @return 已发送或作为最新延后 EMCY 保留时返回 0，输入无效返回 EINVAL，不可用返回 ENODEV；对于已分类错误还会应用配置的 0x1029 响应行为。
error_t canopen_slave_emcy_report(canopen_slave_t self,
                                  const struct canopen_emcy *emcy);

/// @brief 清除本地错误寄存器并发出 EMCY 复位码。
/// @param self [in,out] 已初始化的受控设备实例。
/// @return 已发送或作为最新延后 EMCY 保留时返回 0，实例为空返回 EINVAL，不可用返回 ENODEV。
error_t canopen_slave_emcy_reset(canopen_slave_t self);

/// @brief 发出一个已配置的 SYNC 对象。
/// @param self [in,out] 配置为 SYNC 生产者的已初始化受控设备实例。
/// @return 成功返回 0，不可用返回 ENODEV，处于 Initializing/Stopped 状态或已禁用生产时返回 EPERM。
error_t canopen_slave_sync_send(canopen_slave_t self);

/// @brief 发出一个已配置的 TIME 对象。
/// @param self [in,out] 配置为 TIME 生产者的已初始化受控设备实例。
/// @param timestamp_ms [in] 自 1984-01-01 00:00:00 UTC 起的毫秒数。
/// @return 成功返回 0，时间戳越界返回 EINVAL，不可用返回 ENODEV，处于 Initializing/Stopped 状态或已禁用生产时返回 EPERM。
error_t canopen_slave_time_send(canopen_slave_t self,
                                uint64_t timestamp_ms);

/// @brief 查询一个心跳或 guarding 消费者状态。
/// @param self [in] 已初始化的受控设备实例。
/// @param node_id [in] 远端 node-ID，取值 1 至 127。
/// @param state [out] 当前远端节点状态。
/// @return 已配置并成功拷贝时返回 true；否则返回 false。
bool canopen_slave_node_state_get(canopen_slave_t self, uint8_t node_id,
                                  struct canopen_remote_node_state *state);

#ifdef __cplusplus
}
#endif

#endif /* _CANOPEN_SLAVE_H_ */
