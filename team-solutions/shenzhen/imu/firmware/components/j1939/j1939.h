/// @file  j1939.h
/// @brief J1939-21 传输协议接口。
#ifndef _J1939_H_
#define _J1939_H_

#include "j1939_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化一个 J1939-21 协议对象。
/// @details 仅校验独立于对象的外部配置项，随后整体覆写该对象，
///          不检查其原有字节内容。调用方必须确保此刻没有任何协议调用、
///          回调、任务或 ISR 正在使用 self。
/// @param self [out] 调用方持有的协议对象；其中可以含有任意数据。
/// @param config [in] 调用方持有的配置，将被复制进对象；它不得指向
///        self 内部，且仅在本次调用中需要保持有效。
/// @return 成功返回 0；输入、本地地址或回调非法时返回 `EINVAL`。
error_t j1939_init(j1939_t self, const struct j1939_config *config);

/// @brief 分配并初始化一个 J1939-21 协议对象。
/// @param config [in] 调用方持有的配置，将被复制进对象。
/// @return 分配到的对象指针；分配或初始化失败时返回 NULL。
j1939_t j1939_create(const struct j1939_config *config);

/// @brief 释放动态分配的 J1939-21 协议对象。
/// @details 只有 `j1939_create` 返回的对象才允许被删除。调用方必须确保
///          此刻没有任何回调或并发的协议操作正在进行。
/// @param self [in,out] 所持有对象指针的地址；成功后置为 NULL。
/// @return 成功返回 0；参数或对象指针为 NULL 时返回 `EINVAL`。
error_t j1939_delete(j1939_t *self);

/// @brief 推进传输协议定时器。
/// @param self [in,out] 协议对象。
/// @param elapsed_us [in] 距上次调用所经过的时间，单位为微秒。
/// @return 成功返回 0；对象非法时返回 `EINVAL`。
error_t j1939_on_step(j1939_t self, uint32_t elapsed_us);

/// @brief 在 CAN 总线 bus-off 事件后释放所有活动的 TP 会话。
/// @details 每个被释放的 RX 或 TX 会话都会以 `ENODEV` 调用一次 `on_error`。
///          对象仍保持已初始化状态，待底层 CAN 恢复后可以继续复用。
///          仅当没有其他操作或回调正在使用同一对象时才可调用本函数。
/// @param self [in,out] 需要释放其活动 TP 会话的协议对象。
/// @return 成功返回 0；对象为 NULL 时返回 `EINVAL`。
error_t j1939_on_busoff(j1939_t self);

/// @brief 将一帧已接收的 CAN 帧送入解析器。
/// @param self [in,out] 协议对象。
/// @param frame [in] 已接收的 CAN 帧，仅在本次调用期间被借用。
/// @return 已处理或被忽略时返回 0；输入、元数据、ID 非法或源地址为全局地址时
///         返回 `EINVAL`。源地址为 NULL 的帧不属于本数据/TP 模块的范围，将被忽略。
error_t j1939_on_recv(j1939_t self, const struct j1939_frame *frame);

/// @brief 发送一条 PGN 消息。
/// @details 发送成功只会调用 `on_send`，绝不会调用 `on_message` 或 `on_error`。
///          异步的 TP 失败通过 `on_error` 报告，而同步的校验、资源以及首次
///          提交失败则直接返回。直接发送的帧使用 `priority`；所有传输协议的
///          TP.CM 与 TP.DT 帧固定使用优先级 7。
///          应用层调用不能直接发送 TP.CM 或 TP.DT 这两个 PGN。
///          PGN 59904 要求优先级为 6，且 Request 必须是合法的三字节内容。
/// @param self [in,out] 协议对象。
/// @param priority [in] 应用消息的优先级，0..7；直接发送的帧使用该值。
///        TP 会校验此参数，但在链路上固定使用优先级 7。
/// @param pgn [in] 规范化的参数组编号；若为 PDU1，其 PS 字段必须为 0。
/// @param da [in] PDU1 的目标地址，或广播 TP 使用的全局地址。
/// @param data [in] 载荷数据，在同步的直接 `on_send` 返回前保持有效；
///             TP 载荷会在返回前被复制进实例池。
/// @param len [in] 载荷长度，单位为字节。
/// @return 直接消息已同步提交或 TP 已启动时返回 0；优先级/PGN/地址/长度非法时
///         返回 `EINVAL`，`on_send` 返回错误时透传该错误，存在冲突对端时
///         返回 `EBUSY`，TP 池已满时返回 `ENOSPC`。
error_t j1939_send(j1939_t self, uint8_t priority, uint32_t pgn, uint8_t da,
                   const void *data, uint16_t len);

/// @brief 发送 PGN 59904 Request。
/// @details 本辅助函数始终以优先级 6 发送该 Request。
/// @param self [in,out] 协议对象。
/// @param req_pgn [in] 请求的 PGN。
/// @param da [in] 目标地址。
/// @return 与 `j1939_send` 相同的结果集合；PGN 非法时返回 `EINVAL`。
error_t j1939_request(j1939_t self, uint32_t req_pgn, uint8_t da);

#ifdef __cplusplus
}
#endif

#endif /* _J1939_H_ */
