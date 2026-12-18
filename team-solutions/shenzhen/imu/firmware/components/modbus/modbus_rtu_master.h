/// @file  modbus_rtu_master.h
/// @brief Modbus RTU 主站接口。
#ifndef _MODBUS_RTU_MASTER_H_
#define _MODBUS_RTU_MASTER_H_

#include "modbus_rtu.h"

#ifdef __cplusplus
extern "C"
{
#endif

struct modbus_rtu_master;
typedef struct modbus_rtu_master *modbus_rtu_master_t;

/// @brief Modbus RTU 主站运行时配置。
struct modbus_rtu_master_config
{
    uint32_t interval; ///< 必填的 RTU 帧间隔时间，单位微秒，不得为零。
    void (*on_send)(const void *data, uint32_t len); ///< 必填的同步发送钩子；帧字节为调用局部对象；状态提交之后允许重入接收回调，但禁止调用该实例的其他 API。@note 本库不跟踪发送成功与否。底层硬件错误（UART 溢出、DMA 故障）对协议层不可见。调用方应通过监视主站超时来发现持续性的发送失败。
    void (*on_completion)(modbus_rtu_master_t self, error_t err); ///< 可选的同步终态钩子；会先清除状态，因此支持在此处发起下一个请求；禁止调用该实例的生命周期函数。
};

/// @brief Modbus RTU 主站对象。
struct modbus_rtu_master
{
    struct modbus_rtu_master_config config;
    struct modbus_execute execute;
    bool has_execute;
    uint32_t length;
    uint32_t timeout;
    uint32_t interval;
    _Alignas(uint32_t) union modbus_rtu_buffer buffer;
};

/// @brief 初始化 Modbus RTU 主站对象。
/// @details config 必须独立于 self，且不得指向对象内部。使用另一个外部 config
///          重新初始化会静默取消运行时状态，仅允许在对象处于静止状态时进行。
/// @param self [out] 调用方持有的主站存储空间；其中原有数据内容可以任意。
/// @param config [in] 本次调用有效的独立 config；按值拷贝。
/// @return 成功返回 0，强制输入无效、interval 为零或缺少发送回调时返回 `EINVAL`。
error_t modbus_rtu_master_init(modbus_rtu_master_t self,
                               const struct modbus_rtu_master_config *config);

/// @brief 分配并初始化 Modbus RTU 主站对象。
/// @param config [in] 拷贝到所分配对象中的配置。
/// @return 成功返回分配到的对象指针，失败时返回 NULL。
modbus_rtu_master_t modbus_rtu_master_create(
    const struct modbus_rtu_master_config *config);

/// @brief 停止当前事务并复位运行时状态。
/// @param self [in,out] 主站对象。
/// @return 成功返回 0，对象为 NULL 时返回 `EINVAL`。
error_t modbus_rtu_master_stop(modbus_rtu_master_t self);

/// @brief 销毁 Modbus RTU 主站对象。
/// @details 只有 `modbus_rtu_master_create` 返回的对象才允许销毁。
///          不得在该对象的发送回调中销毁它。
/// @param self [in,out] 所持有对象指针的地址；成功后置为 NULL。
/// @return 成功返回 0，输入无效时返回 `EINVAL`。
error_t modbus_rtu_master_delete(modbus_rtu_master_t *self);

/// @brief 查询 RX 缓冲区中剩余的空闲字节数。
/// @param self [in] 主站对象。
/// @return 剩余容量；对象为 NULL 或缓冲区已满时返回 0。
uint32_t modbus_rtu_master_buffer_size(modbus_rtu_master_t self);

/// @brief 查询 RX 缓冲区中的可写地址。
/// @param self [in,out] 主站对象。
/// @return 接收字节的目标地址；对象为 NULL 或缓冲区已满时返回 NULL；
///         该地址在下一次接收、停止或事务操作之前有效。
void *modbus_rtu_master_buffer_addr(modbus_rtu_master_t self);

/// @brief 处理超时与帧间隔的时基回调。
/// @param self [in,out] 主站对象。
/// @param elapsed_us [in] 距上次调用所经过的微秒数。
/// @return 成功返回 0，对象为 NULL 时返回 `EINVAL`。
error_t modbus_rtu_master_on_step(modbus_rtu_master_t self, uint32_t elapsed_us);

/// @brief 将接收到的字节送入主站解析器。
/// @param self [in,out] 主站对象。
/// @param data [in] 接收到的字节；仅当 len 为 0 时才允许为 NULL。传入与当前
///        `buffer_addr` 完全相同的指针时，会直接提交已写入该处的字节而不做
///        拷贝；与该实例存在其他形式的重叠属非法用法。
/// @param len [in] 接收长度，单位为字节。
/// @return 成功返回 0，输入无效时返回 `EINVAL`，溢出时返回 `EMSGSIZE`。
error_t modbus_rtu_master_on_recv(modbus_rtu_master_t self, const void *data, uint32_t len);

/// @brief 启动一个 Modbus 事务。
/// @details 描述符在内部被拷贝，调用方无需保证其生命周期。当 cmd ==
///          MODBUS_READ_WRITE_REGS 时，read_data 与 write_data 指针必须保持有效
///          直到 on_completion 触发，且 write_data 内容保持不变。对于其他命令，
///          data 必须保持有效直到 on_completion 触发，写命令下其内容保持不变。
/// @param self [in,out] 主站对象。
/// @param execute [in] 事务描述符，RTU ID 取值 0..247；其中嵌套的数据缓冲区
///        一直被借用，直至终态完成回调触发。
/// @return 成功启动返回 0，描述符无效时返回 `EINVAL`，已有请求在执行时返回 `EBUSY`。
error_t modbus_rtu_master_execution(modbus_rtu_master_t self,
                                    const struct modbus_execute *execute);

#ifdef __cplusplus
}
#endif

#endif /* _MODBUS_RTU_MASTER_H_ */
