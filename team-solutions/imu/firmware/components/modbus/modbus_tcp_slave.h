/// @file  modbus_tcp_slave.h
/// @brief Modbus TCP 从站（服务端）接口。
#ifndef _MODBUS_TCP_SLAVE_H_
#define _MODBUS_TCP_SLAVE_H_

#include "modbus_tcp.h"

#ifdef __cplusplus
extern "C"
{
#endif

struct modbus_tcp_slave;
typedef struct modbus_tcp_slave *modbus_tcp_slave_t;

/// @brief Modbus TCP 从站配置。
struct modbus_tcp_slave_config
{
    void (*on_send)(const void *data, uint32_t len); ///< 必填的同步发送钩子；响应为调用局部对象；调用期间禁止对该实例执行生命周期、解析器及注册表操作。@note 本库不跟踪发送成功与否。持续性的发送失败通常表现为：下一次接收检测到流错误时触发 @p on_disconnect 回调。
    void (*on_disconnect)(modbus_tcp_slave_t self, error_t error); ///< 必填的同步致命停止通知；此时对象已处于停止状态；套接字策略完全由调用方负责；回调期间禁止调用该实例的生命周期函数。
};

/// @brief Modbus TCP 从站对象。
struct modbus_tcp_slave
{
    struct modbus_tcp_slave_config config;
    struct modbus_message message;
    struct modbus_slave_root slave;
    struct
    {
        bool stopped;
        uint32_t rx_length;
    };
    _Alignas(uint32_t) union modbus_tcp_buffer rx_buffer;
    _Alignas(uint32_t) union modbus_tcp_buffer tx_buffer;
};

/// @brief 初始化 Modbus TCP 从站对象。
/// @details config 必须独立于 self。初始化过程只校验外部 config，随后整体覆写
///          对象并建立一个全新的可用实例，不检查原有字节内容。
///          根节点 (id 0) 初始不带任何回调；初始化之后请通过
///          @ref modbus_tcp_slave_create_node 按单元 ID 添加各自的读/写处理函数。
///          仅在协议对象处于静止状态时才能重新初始化；套接字与传输策略由调用方负责。
/// @param self [out] 调用方持有的从站存储空间；其中原有数据内容可以任意。
/// @param config [in] 本次调用有效的独立 config；按值拷贝。
/// @return 成功返回 0，强制输入无效或缺少发送/断连回调时返回 `EINVAL`。
error_t modbus_tcp_slave_init(modbus_tcp_slave_t self,
                              const struct modbus_tcp_slave_config *config);

/// @brief 分配并初始化一个 Modbus TCP 从站对象。
/// @param config [in] 拷贝到所分配对象中的独立配置。
/// @return 成功返回分配到的对象指针，分配或初始化失败时返回 NULL。
modbus_tcp_slave_t modbus_tcp_slave_create(
    const struct modbus_tcp_slave_config *config);

/// @brief 停止协议处理、丢弃流状态并释放子节点。
/// @param self [in,out] 从站对象。
/// @return 成功返回 0，参数为 NULL 时返回 `EINVAL`。
/// @note 本函数不会关闭套接字，也不会触发 `on_disconnect`。
///       对象停止后会拒绝协议操作，直到调用方准备复用它并再次调用
///       `modbus_tcp_slave_init` 为止。
error_t modbus_tcp_slave_stop(modbus_tcp_slave_t self);

/// @brief 释放动态分配的 Modbus TCP 从站对象。
/// @details 只有 `modbus_tcp_slave_create` 返回的对象才允许删除。
///          动态子节点被释放，静态子节点被摘除。
/// @param self [in,out] 所持有对象指针的地址；成功后置为 NULL。
/// @return 成功返回 0，输入无效时返回 `EINVAL`。
error_t modbus_tcp_slave_delete(modbus_tcp_slave_t *self);

/// @brief 将接收到的 TCP 字节送入从站解析器。
/// @details 处理 TCP 报文粘包：解析器会不断累积字节，直到拼装出完整的
///          MBAP 头 + PDU 帧。
///          一个 TCP 段中的多个 Modbus 帧会被依次处理。
/// @param self [in,out] 从站对象。
/// @param data [in] 接收到的字节；仅当 len 为 0 时才允许为 NULL。
/// @param len [in] 接收长度，单位字节。
/// @return 成功返回 0，输入无效时返回 `EINVAL`，处于停止状态时返回 `ENODEV`，
///         MBAP 头非法时返回 `EINVAL`，ADU 超出接收容量时返回 `EMSGSIZE`。
error_t modbus_tcp_slave_on_recv(modbus_tcp_slave_t self, const void *data, uint32_t len);

/// @brief 将一个从站节点加入从站列表。
/// @param self [in,out] 从站对象。
/// @param node [in,out] 调用方持有的节点，其列表链接会被更新。
/// @return 成功返回 0，输入无效时返回 `EINVAL`，节点已有归属或重复时返回
///         `EEXIST`，处于停止状态时返回 `ENODEV`。
error_t modbus_tcp_slave_add_node(modbus_tcp_slave_t self, modbus_slave_t node);

/// @brief 创建并加入一个从站节点。
/// @param self [in,out] 从站对象。
/// @param id [in] 从站 ID。
/// @param on_read [in] 同步读回调；传 NULL 表示禁用该节点的读操作。
/// @param on_write [in] 同步写回调；传 NULL 表示禁用该节点的写操作。
/// @return 成功返回新建节点的指针，输入无效或重复、分配失败或处于停止状态时返回 NULL。
modbus_slave_t modbus_tcp_slave_create_node(modbus_tcp_slave_t self,
                                            uint8_t id,
                                            modbus_exception_t (*on_read)(struct modbus_message *),
                                            modbus_exception_t (*on_write)(const struct modbus_message *));

/// @brief 移除某个节点，但不释放它。
/// @param self [in,out] 从站对象。
/// @param id [in] 从站 ID。
/// @return 成功或 ID 不存在时返回 0，参数为 NULL 时返回 `EINVAL`，处于停止状态时返回 `ENODEV`。
error_t modbus_tcp_slave_remove_node(modbus_tcp_slave_t self, uint8_t id);

/// @brief 移除并释放某个节点。
/// @param self [in,out] 从站对象。
/// @param id [in] 从站 ID。
/// @return 成功或 ID 不存在时返回 0，参数为 NULL 时返回 `EINVAL`，节点属于
///         调用方持有的存储时返回 `EPERM`，处于停止状态时返回 `ENODEV`。
error_t modbus_tcp_slave_delete_node(modbus_tcp_slave_t self, uint8_t id);

#ifdef __cplusplus
}
#endif

#endif /* _MODBUS_TCP_SLAVE_H_ */
