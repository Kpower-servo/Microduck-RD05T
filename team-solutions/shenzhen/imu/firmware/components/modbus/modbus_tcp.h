/// @file  modbus_tcp.h
/// @brief Modbus TCP 线上缓冲区结构与流式工具接口。
#ifndef _MODBUS_TCP_H_
#define _MODBUS_TCP_H_

#include "modbus_define.h"

#include <stddef.h>

#pragma pack(push, 1)

/// @brief 固定七字节的 Modbus TCP 应用协议头。
struct modbus_tcp_mbap_wire
{
    uint16_t transaction_id;
    uint16_t protocol_id;
    uint16_t length;
    uint8_t unit_id;
};

/// @brief 单字节 PDU 功能码前缀。
struct modbus_tcp_function_wire
{
    uint8_t function;
};

/// @brief 固定读请求 PDU。
struct modbus_tcp_read_request_wire
{
    uint8_t function;
    uint16_t address;
    uint16_t quantity;
};

/// @brief 固定单点写请求或响应 PDU。
struct modbus_tcp_write_single_wire
{
    uint8_t function;
    uint16_t address;
    uint16_t value;
};

/// @brief 写多个请求前缀，后接打包后的值。
struct modbus_tcp_write_multiple_wire
{
    uint8_t function;
    uint16_t address;
    uint16_t quantity;
    uint8_t byte_count;
    uint8_t data[];
};

/// @brief 写多个寄存器请求前缀，后接大端字。
struct modbus_tcp_write_multiple_registers_wire
{
    uint8_t function;
    uint16_t address;
    uint16_t quantity;
    uint8_t byte_count;
    uint16_t data[];
};

/// @brief 组合读/写请求前缀，后接写入寄存器的字节。
struct modbus_tcp_read_write_wire
{
    uint8_t function;
    uint16_t read_address;
    uint16_t read_quantity;
    uint16_t write_address;
    uint16_t write_quantity;
    uint8_t byte_count;
    uint16_t data[];
};

/// @brief 读响应前缀，后接打包后的线圈或寄存器字节。
struct modbus_tcp_read_response_wire
{
    uint8_t function;
    uint8_t byte_count;
    uint8_t data[];
};

/// @brief 读寄存器响应前缀，后接大端字。
struct modbus_tcp_read_registers_response_wire
{
    uint8_t function;
    uint8_t byte_count;
    uint16_t data[];
};

/// @brief 固定写多个响应 PDU。
struct modbus_tcp_write_response_wire
{
    uint8_t function;
    uint16_t address;
    uint16_t quantity;
};

/// @brief 固定异常响应 PDU。
struct modbus_tcp_exception_wire
{
    uint8_t function;
    uint8_t exception;
};

/// @brief 持有一个最大尺寸 PDU 缓冲区的紧凑 PDU 视图集合。
union modbus_tcp_pdu_buffer
{
    struct modbus_tcp_function_wire function;
    struct modbus_tcp_read_request_wire read_request;
    struct modbus_tcp_write_single_wire write_single;
    struct modbus_tcp_write_multiple_wire write_multiple;
    struct modbus_tcp_write_multiple_registers_wire write_multiple_registers;
    struct modbus_tcp_read_write_wire read_write;
    struct modbus_tcp_read_response_wire read_response;
    struct modbus_tcp_read_registers_response_wire read_registers_response;
    struct modbus_tcp_write_response_wire write_response;
    struct modbus_tcp_exception_wire exception;
};

/// @brief 持有完整协议字节缓冲区的紧凑 TCP 视图集合。
union modbus_tcp_buffer
{
    uint8_t bytes[MODBUS_TCP_BUFFER_SIZE];
    struct modbus_tcp_mbap_wire mbap;
};

#pragma pack(pop)

_Static_assert(sizeof(struct modbus_tcp_mbap_wire) == MODBUS_TCP_MBAP_SIZE,
               "TCP MBAP layout mismatch");
_Static_assert(offsetof(struct modbus_tcp_mbap_wire, protocol_id) == 2U,
               "TCP MBAP protocol identifier offset mismatch");
_Static_assert(offsetof(struct modbus_tcp_mbap_wire, length) == 4U,
               "TCP MBAP length offset mismatch");
_Static_assert(offsetof(struct modbus_tcp_mbap_wire, unit_id) == 6U,
               "TCP MBAP unit identifier offset mismatch");
_Static_assert(sizeof(struct modbus_tcp_function_wire) == 1U,
               "TCP function prefix layout mismatch");
_Static_assert(sizeof(struct modbus_tcp_read_request_wire) == 5U,
               "TCP read request layout mismatch");
_Static_assert(offsetof(struct modbus_tcp_read_request_wire, quantity) == 3U,
               "TCP read quantity offset mismatch");
_Static_assert(sizeof(struct modbus_tcp_write_single_wire) == 5U,
               "TCP single-write layout mismatch");
_Static_assert(offsetof(struct modbus_tcp_write_single_wire, value) == 3U,
               "TCP single-write value offset mismatch");
_Static_assert(sizeof(struct modbus_tcp_write_multiple_wire) == 6U,
               "TCP multiple-write prefix layout mismatch");
_Static_assert(offsetof(struct modbus_tcp_write_multiple_wire, data) == 6U,
               "TCP multiple-write data offset mismatch");
_Static_assert(sizeof(struct modbus_tcp_write_multiple_registers_wire) == 6U,
               "TCP multiple-register prefix layout mismatch");
_Static_assert(offsetof(struct modbus_tcp_write_multiple_registers_wire, data) == 6U,
               "TCP multiple-register data offset mismatch");
_Static_assert(sizeof(struct modbus_tcp_read_write_wire) == 10U,
               "TCP read/write prefix layout mismatch");
_Static_assert(offsetof(struct modbus_tcp_read_write_wire, data) == 10U,
               "TCP read/write data offset mismatch");
_Static_assert(sizeof(struct modbus_tcp_read_response_wire) == 2U,
               "TCP read response prefix layout mismatch");
_Static_assert(offsetof(struct modbus_tcp_read_response_wire, data) == 2U,
               "TCP read response data offset mismatch");
_Static_assert(sizeof(struct modbus_tcp_read_registers_response_wire) == 2U,
               "TCP register response prefix layout mismatch");
_Static_assert(offsetof(struct modbus_tcp_read_registers_response_wire, data) == 2U,
               "TCP register response data offset mismatch");
_Static_assert(sizeof(struct modbus_tcp_write_response_wire) == 5U,
               "TCP multiple-write response layout mismatch");
_Static_assert(sizeof(struct modbus_tcp_exception_wire) == 2U,
               "TCP exception response layout mismatch");
_Static_assert(sizeof(union modbus_tcp_pdu_buffer) == 10U,
               "TCP PDU view size mismatch");
_Static_assert(sizeof(union modbus_tcp_buffer) == MODBUS_TCP_BUFFER_SIZE,
               "TCP ADU buffer size mismatch");

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 构造 MBAP 头，并通过给定回调发送 PDU 帧。
/// @param on_send [in] 必填的同步发送回调。
/// @param tx_buffer [out] 持有 MBAP 与 PDU 字节的发送用联合体。
/// @param tid [in] 事务 ID。
/// @param unit_id [in] 单元标识符。
/// @param pdu [in] PDU 载荷，仅在本次调用期间被借用。
/// @param pdu_len [in] PDU 长度，单位字节。
/// @return 成功返回 0，输入无效或协议长度非法时返回 `EINVAL`，配置的联合体
///         容纳不下该 PDU 时返回 `EMSGSIZE`，缺少发送钩子时返回 `ENODEV`。
error_t modbus_tcp_send(void (*on_send)(const void *, uint32_t),
                        union modbus_tcp_buffer *tx_buffer,
                        uint16_t tid, uint8_t unit_id,
                        const uint8_t *pdu, uint32_t pdu_len);

/// @brief 送入接收到的 TCP 字节，用于流重组。
/// @details 完整的 ADU 直接从调用方持有的联合体中解析。
/// @param rx_buffer [in,out] 应用层持有的流式联合体。
/// @param rx_length [in,out] 当前填充量，随帧被消费而更新。
/// @param rx_size [in] 生效的 RX 容量，单位字节，不得超过联合体大小。
/// @param data [in] 接收到的字节；仅当 len 为 0 时才允许为 NULL。它可以与
///        rx_buffer 中恰好可写的尾部地址相同；其他形式的重叠属非法用法。
/// @param len [in] 接收长度，单位字节。
/// @param handler [in] 可选的同步整帧回调；帧与 rx_buffer 共用同一内存，
///        仅在回调执行期间有效。
/// @param ctx [in] 原样透传给回调的不透明上下文。
/// @return 成功返回 0，参数无效或缓冲区状态非法时返回 `EINVAL`，MBAP 元数据
///         非法时返回 `EINVAL`，ADU 无法容纳时返回 `EMSGSIZE`。
error_t modbus_tcp_recv(union modbus_tcp_buffer *rx_buffer,
                        uint32_t *rx_length, uint32_t rx_size,
                        const void *data, uint32_t len,
                        void (*handler)(const union modbus_tcp_buffer *frame,
                                        uint32_t frame_len, void *ctx),
                        void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* _MODBUS_TCP_H_ */
