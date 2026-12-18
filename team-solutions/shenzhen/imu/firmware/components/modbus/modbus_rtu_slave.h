/// @file  modbus_rtu_slave.h
/// @brief Modbus RTU 从站接口。
#ifndef _MODBUS_RTU_SLAVE_H_
#define _MODBUS_RTU_SLAVE_H_

#include "modbus_rtu.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief Modbus RTU 从站运行时配置。
struct modbus_rtu_slave_config
{
    uint32_t interval; ///< 必填的 RTU 帧间隔时间，单位微秒，不得为零。
    void (*on_send)(const void *data, uint32_t len); ///< 必填的同步发送钩子；响应为调用局部对象；调用期间禁止对该实例执行生命周期、解析器及注册表操作。@note 本库不跟踪发送成功与否。底层硬件错误（UART 溢出、DMA 故障）对协议层不可见。响应发送失败会使主站一直等待；只能依靠主站超时或外部链路监控来恢复。
    modbus_exception_t (*on_read)(struct modbus_message *); ///< 可选的同步根节点读钩子；返回 0 或 Modbus 异常码；可设置 message->data；调用期间禁止对该实例执行生命周期、解析器及注册表操作。
    modbus_exception_t (*on_write)(const struct modbus_message *); ///< 可选的同步根节点写钩子；返回 0 或 Modbus 异常码；message 为调用局部对象；调用期间禁止对该实例执行生命周期、解析器及注册表操作。
};

/// @brief Modbus RTU 从站对象。
typedef struct modbus_rtu_slave
{
    struct modbus_rtu_slave_config config;
    uint32_t length;
    uint32_t interval;
    struct modbus_message message;
    struct modbus_slave_root slave;
    _Alignas(uint32_t) union modbus_rtu_buffer buffer;
} *modbus_rtu_slave_t;

/// @brief 初始化 Modbus RTU 从站对象。
/// @details config 必须独立于 self。初始化过程只校验外部 config，随后整体覆写
///          对象并建立一个全新的可用实例，不检查原有字节内容。
///          若已有实例持有子节点，须先调用 `stop`。
/// @param self [out] 调用方持有的从站存储空间；其中原有数据内容可以任意。
/// @param config [in] 本次调用有效的独立 config；按值拷贝。
/// @return 成功返回 0，强制输入无效、interval 为零或缺少发送回调时返回 `EINVAL`。
error_t modbus_rtu_slave_init(modbus_rtu_slave_t self,
                              const struct modbus_rtu_slave_config *config);

/// @brief 分配并初始化 Modbus RTU 从站对象。
/// @param config [in] 拷贝到所分配对象中的配置。
/// @return 成功返回分配到的对象指针，失败时返回 NULL。
modbus_rtu_slave_t modbus_rtu_slave_create(
    const struct modbus_rtu_slave_config *config);

/// @brief 停止从站运行时状态并释放子节点。
/// @param self [in,out] 从站对象。
/// @return 成功返回 0，参数为 NULL 时返回 `EINVAL`。
error_t modbus_rtu_slave_stop(modbus_rtu_slave_t self);

/// @brief 销毁从站对象。
/// @details 只有 `modbus_rtu_slave_create` 返回的对象才允许销毁。
///          动态子节点被释放，静态子节点被摘除。
/// @param self [in,out] 所持有对象指针的地址；成功后置为 NULL。
/// @return 成功返回 0，输入无效时返回 `EINVAL`。
error_t modbus_rtu_slave_delete(modbus_rtu_slave_t *self);

/// @brief 用于帧间隔检测的时基回调。
/// @param self [in,out] 从站对象。
/// @param elapsed_us [in] 距上次调用所经过的微秒数。
/// @return 成功返回 0，参数为 NULL 时返回 `EINVAL`。
error_t modbus_rtu_slave_on_step(modbus_rtu_slave_t self, uint32_t elapsed_us);

/// @brief 将接收到的字节送入从站解析器。
/// @param self [in,out] 从站对象。
/// @param data [in] 接收到的字节；仅当 len 为 0 时才允许为 NULL。传入与当前
///        `buffer_addr` 完全相同的指针时，会直接提交已写入该处的字节而不做
///        拷贝；与该实例存在其他形式的重叠属非法用法。
/// @param len [in] 接收长度，单位为字节。
/// @return 成功返回 0，输入无效或溢出时返回 `EINVAL`。
error_t modbus_rtu_slave_on_recv(modbus_rtu_slave_t self, const void *data, uint32_t len);

/// @brief 将一个从站节点加入从站列表。
/// @param self [in,out] 从站对象。
/// @param node [in,out] 调用方持有的节点，其列表链接会被更新。
/// @return 成功返回 0，参数为 NULL 或 RTU ID 为保留值时返回 `EINVAL`，
///         节点已有归属或重复时返回 `EEXIST`。
error_t modbus_rtu_slave_add_node(modbus_rtu_slave_t self, modbus_slave_t node);

/// @brief 创建并加入一个从站节点。
/// @param self [in,out] 从站对象。
/// @param id [in] RTU 从站 ID，取值范围 0..247；0 表示广播根节点。
/// @param on_read [in] 同步读回调；传 NULL 表示禁用该节点的读操作。
/// @param on_write [in] 同步写回调；传 NULL 表示禁用该节点的写操作。
/// @return 成功返回新建节点的指针，输入无效、ID 为保留值、节点重复或分配失败时返回 NULL。
modbus_slave_t modbus_rtu_slave_create_node(modbus_rtu_slave_t self,
                                            uint8_t id,
                                            modbus_exception_t (*on_read)(struct modbus_message *),
                                            modbus_exception_t (*on_write)(const struct modbus_message *));

/// @brief 移除某个节点，但不释放它。
/// @param self [in,out] 从站对象。
/// @param id [in] 从站 ID。
/// @return 成功或 ID 不存在时返回 0，参数为 NULL 或 ID 为保留值时返回 `EINVAL`。
error_t modbus_rtu_slave_remove_node(modbus_rtu_slave_t self, uint8_t id);

/// @brief 移除并释放某个节点。
/// @param self [in,out] 从站对象。
/// @param id [in] 从站 ID。
/// @return 成功或 ID 不存在时返回 0，参数为 NULL 或 ID 为保留值时返回 `EINVAL`，
///         节点属于调用方持有的存储时返回 `EPERM`。
error_t modbus_rtu_slave_delete_node(modbus_rtu_slave_t self, uint8_t id);

/// @brief 查询 RX 缓冲区中剩余的空闲字节数。
/// @param self [in] 从站对象。
/// @return 剩余容量；参数为 NULL 或缓冲区已满时返回 0。
uint32_t modbus_rtu_slave_buffer_size(modbus_rtu_slave_t self);

/// @brief 查询 RX 缓冲区中的可写地址。
/// @param self [in,out] 从站对象。
/// @return 接收字节的目标地址；参数为 NULL 或缓冲区已满时返回 NULL；
///         该地址在接收、步进、停止或注册表使用之前有效。
void *modbus_rtu_slave_buffer_addr(modbus_rtu_slave_t self);

#ifdef __cplusplus
}
#endif

#endif /* _MODBUS_RTU_SLAVE_H_ */
