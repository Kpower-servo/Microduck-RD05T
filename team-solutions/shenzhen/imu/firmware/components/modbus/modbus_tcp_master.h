/// @file  modbus_tcp_master.h
/// @brief Modbus TCP 主站（客户端）接口。
#ifndef _MODBUS_TCP_MASTER_H_
#define _MODBUS_TCP_MASTER_H_

#include "modbus_tcp.h"

#ifdef __cplusplus
extern "C"
{
#endif

struct modbus_tcp_master;
typedef struct modbus_tcp_master *modbus_tcp_master_t;

/// @brief Modbus TCP 主站配置。
struct modbus_tcp_master_config
{
    uint32_t interval; ///< 为保持源码兼容性而保留；TCP 帧按 MBAP 长度字段解析。
    void (*on_send)(const void *data, uint32_t len); ///< 必填的同步发送钩子；帧字节为调用局部对象；状态提交之后允许重入接收回调，但禁止调用该实例的其他 API。@note 本库不跟踪发送成功与否。持续性的发送失败通常表现为：下一次接收检测到流错误时触发 @p on_disconnect 回调，或者在响应始终未到达时触发主站超时。
    void (*on_completion)(modbus_tcp_master_t self, error_t err); ///< 可选的同步终态钩子；会先清除状态，因此支持在此处发起下一个请求；禁止调用该实例的生命周期函数。
    void (*on_disconnect)(modbus_tcp_master_t self, error_t error); ///< 必填的同步致命停止通知；此时对象已处于停止状态；套接字策略完全由调用方负责；回调期间禁止调用该实例的生命周期函数。
};

/// @brief Modbus TCP 主站对象。
struct modbus_tcp_master
{
    struct modbus_tcp_master_config config;
    struct
    {
        struct modbus_execute execute;
        bool has_execute;
        bool stopped;
        bool completion_pending;
        error_t completion_result;
        uint16_t next_transaction_id;
        uint16_t active_transaction_id;
        uint32_t rx_length;
        uint32_t timeout;
        uint32_t interval;
    };
    _Alignas(uint32_t) union modbus_tcp_buffer buffer;
};

/// @brief 初始化 Modbus TCP 主站对象。
/// @details config 必须独立于 self，且不得指向对象内部。初始化过程只校验该外部
///          config，随后整体覆写对象并建立一个全新的可用实例，不检查原有字节
///          内容。仅在协议对象处于静止状态时才能重新初始化；传输策略由调用方负责。
/// @param self [out] 调用方持有的主站存储空间；其中原有数据内容可以任意。
/// @param config [in] 本次调用期间有效的独立 config；按值拷贝；回调目标必须在
///        对象的整个生命周期内保持可用。
/// @return 成功返回 0，强制指针无效或缺少发送/断连回调时返回 `EINVAL`。
error_t modbus_tcp_master_init(modbus_tcp_master_t self,
                               const struct modbus_tcp_master_config *config);

/// @brief 分配并初始化一个 Modbus TCP 主站对象。
/// @param config [in] 拷贝到所分配对象中的独立配置。
/// @return 成功返回分配到的对象指针，分配或初始化失败时返回 NULL。
modbus_tcp_master_t modbus_tcp_master_create(
    const struct modbus_tcp_master_config *config);

/// @brief 停止协议处理并丢弃全部运行时状态。
/// @param self [in,out] 主站对象。
/// @return 成功返回 0，对象为 NULL 时返回 `EINVAL`。
/// @note 本函数不会关闭套接字，也不会触发任何回调。
///       取消过程是静默的；对象停止后会拒绝协议操作，直到调用方准备复用该协议
///       实例并再次调用 `modbus_tcp_master_init` 为止。
error_t modbus_tcp_master_stop(modbus_tcp_master_t self);

/// @brief 释放动态分配的 Modbus TCP 主站对象。
/// @details 只有 `modbus_tcp_master_create` 返回的对象才允许删除。
///          不得在该对象的任一回调中删除它。
/// @param self [in,out] 所持有对象指针的地址；成功后置为 NULL。
/// @return 成功返回 0，输入无效时返回 `EINVAL`。
error_t modbus_tcp_master_delete(modbus_tcp_master_t *self);

/// @brief 查询 RX 缓冲区中剩余的空闲字节数。
/// @param self [in] 主站对象。
/// @return 剩余字节数；对象为 NULL、已停止或缓冲区已满时返回 0。
uint32_t modbus_tcp_master_buffer_size(modbus_tcp_master_t self);

/// @brief 查询 RX 缓冲区中的可写地址。
/// @param self [in,out] 主站对象。
/// @return 可写尾部指针；对象为 NULL、已停止或缓冲区已满时返回 NULL；
///         该指针在下一次接收、停止或事务操作之前有效。
void *modbus_tcp_master_buffer_addr(modbus_tcp_master_t self);

/// @brief 处理当前活动请求超时的时基回调。
/// @param self [in,out] 主站对象。
/// @param elapsed_us [in] 距上次调用所经过的微秒数。
/// @return 成功返回 0，对象为 NULL 时返回 `EINVAL`，处于停止状态时返回 `ENODEV`。
/// @note 超时完成会先清除事务状态，再触发回调。
error_t modbus_tcp_master_on_step(modbus_tcp_master_t self, uint32_t elapsed_us);

/// @brief 将接收到的字节送入主站解析器。
/// @param self [in,out] 主站对象。
/// @param data [in] 流式字节；仅当 len 为 0 时才允许为 NULL。传入与当前
///        `buffer_addr` 完全相同的指针时，会直接提交已写入该处的字节而不做
///        拷贝；与该实例存在其他形式的重叠属非法用法。
/// @param len [in] 字节数。
/// @return 成功返回 0，强制指针无效时返回 `EINVAL`，处于停止状态时返回 `ENODEV`，
///         MBAP 头非法时返回 `EINVAL`，ADU 超出接收容量时返回 `EMSGSIZE`。
///         致命的流错误会先停止该对象，再以同一个致命错误触发必填的
///         `on_disconnect` 回调。
error_t modbus_tcp_master_on_recv(modbus_tcp_master_t self, const void *data, uint32_t len);

/// @brief 启动一个 Modbus 事务。
/// @details 描述符在内部被拷贝，调用方无需保证其生命周期。当 cmd ==
///          MODBUS_READ_WRITE_REGS 时，read_data 与 write_data 指针必须保持有效
///          直到 on_completion 触发，且 write_data 内容保持不变。对于其他命令，
///          data 必须保持有效直到 on_completion 触发，写命令下其内容保持不变。
/// @param self [in,out] 主站对象。
/// @param execute [in] 事务描述符；其中嵌套的数据缓冲区一直被借用，直至终态
///        完成回调触发。
/// @return 成功启动返回 0，描述符无效时返回 `EINVAL`，处于停止状态时返回
///         `ENODEV`，已有请求在执行时返回 `EBUSY`。
error_t modbus_tcp_master_execution(modbus_tcp_master_t self,
                                    const struct modbus_execute *execute);

#ifdef __cplusplus
}
#endif

#endif /* _MODBUS_TCP_MASTER_H_ */
