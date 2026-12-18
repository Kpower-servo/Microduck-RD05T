/// @file  modbus_rtu.h
/// @brief Modbus RTU 线上缓冲区结构定义与 CRC 接口。
#ifndef _MODBUS_RTU_H_
#define _MODBUS_RTU_H_

#include "modbus_define.h"

#include <stddef.h>

#pragma pack(push, 1)

/// @brief RTU 固定的功能码、地址与命令前缀。
struct modbus_rtu_head_wire
{
    uint8_t id;
    uint8_t cmd;
    uint16_t addr;
};

/// @brief RTU 固定读请求，含小端 CRC。
struct modbus_rtu_read_request_wire
{
    uint8_t id;
    uint8_t cmd;
    uint16_t addr;
    uint16_t len;
    uint16_t crc;
};

/// @brief RTU 写多个寄存器请求前缀，后接寄存器字。
struct modbus_rtu_write_multiple_registers_wire
{
    uint8_t id;
    uint8_t cmd;
    uint16_t addr;
    uint16_t len;
    uint8_t cnt;
    uint16_t data[];
};

/// @brief RTU 组合读/写请求前缀，后接写入字。
struct modbus_rtu_read_write_wire
{
    uint8_t id;
    uint8_t cmd;
    uint16_t read_addr;
    uint16_t read_len;
    uint16_t write_addr;
    uint16_t write_len;
    uint8_t cnt;
    uint16_t data[];
};

/// @brief RTU 写多个线圈请求前缀，后接打包后的线圈字节。
struct modbus_rtu_write_multiple_coils_wire
{
    uint8_t id;
    uint8_t cmd;
    uint16_t addr;
    uint16_t len;
    uint8_t cnt;
    uint8_t data[];
};

/// @brief RTU 读寄存器响应前缀，后接寄存器字。
struct modbus_rtu_read_registers_wire
{
    uint8_t id;
    uint8_t cmd;
    uint8_t cnt;
    uint16_t data[];
};

/// @brief RTU 读线圈响应前缀，后接打包后的线圈字节。
struct modbus_rtu_read_coils_wire
{
    uint8_t id;
    uint8_t cmd;
    uint8_t cnt;
    uint8_t data[];
};

/// @brief RTU 固定写响应，含小端 CRC。
struct modbus_rtu_write_response_wire
{
    uint8_t id;
    uint8_t cmd;
    uint16_t addr;
    uint16_t len;
    uint16_t crc;
};

/// @brief RTU 固定单点写请求或响应。
struct modbus_rtu_write_single_wire
{
    uint8_t id;
    uint8_t cmd;
    uint16_t addr;
    uint16_t data;
    uint16_t crc;
};

/// @brief RTU 固定异常响应。
struct modbus_rtu_exception_wire
{
    uint8_t id;
    uint8_t cmd;
    uint8_t error;
    uint16_t crc;
};

/// @brief 变长 RTU 帧的小端 CRC 尾部。
struct modbus_rtu_crc_wire
{
    uint16_t crc;
};

/// @brief 持有完整协议字节缓冲区的紧凑 RTU 视图集合。
union modbus_rtu_buffer
{
    uint8_t bytes[MODBUS_RTU_BUFFER_SIZE];
    struct modbus_rtu_head_wire head;
    struct modbus_rtu_read_request_wire read_req;
    struct modbus_rtu_write_multiple_registers_wire write_mul_regs_req;
    struct modbus_rtu_write_multiple_coils_wire write_mul_coil_req;
    struct modbus_rtu_read_registers_wire read_regs_res;
    struct modbus_rtu_read_coils_wire read_coil_res;
    struct modbus_rtu_write_response_wire write_mul_res;
    struct modbus_rtu_write_single_wire write_single;
    struct modbus_rtu_exception_wire error_res;
};

#pragma pack(pop)

_Static_assert(sizeof(struct modbus_rtu_head_wire) == 4U,
               "RTU fixed header layout mismatch");
_Static_assert(sizeof(struct modbus_rtu_read_request_wire) == 8U,
               "RTU read request layout mismatch");
_Static_assert(offsetof(struct modbus_rtu_read_request_wire, addr) == 2U,
               "RTU read address offset mismatch");
_Static_assert(offsetof(struct modbus_rtu_read_request_wire, len) == 4U,
               "RTU read quantity offset mismatch");
_Static_assert(offsetof(struct modbus_rtu_read_request_wire, crc) == 6U,
               "RTU read CRC offset mismatch");
_Static_assert(sizeof(struct modbus_rtu_write_multiple_coils_wire) == 7U,
               "RTU multiple-coil prefix layout mismatch");
_Static_assert(offsetof(struct modbus_rtu_write_multiple_coils_wire, data) == 7U,
               "RTU multiple-coil data offset mismatch");
_Static_assert(sizeof(struct modbus_rtu_write_multiple_registers_wire) == 7U,
               "RTU multiple-register prefix layout mismatch");
_Static_assert(offsetof(struct modbus_rtu_write_multiple_registers_wire, data) == 7U,
               "RTU multiple-register data offset mismatch");
_Static_assert(sizeof(struct modbus_rtu_read_write_wire) == 11U,
               "RTU read/write prefix layout mismatch");
_Static_assert(offsetof(struct modbus_rtu_read_write_wire, data) == 11U,
               "RTU read/write data offset mismatch");
_Static_assert(sizeof(struct modbus_rtu_read_registers_wire) == 3U,
               "RTU register response prefix layout mismatch");
_Static_assert(offsetof(struct modbus_rtu_read_registers_wire, data) == 3U,
               "RTU register response data offset mismatch");
_Static_assert(sizeof(struct modbus_rtu_read_coils_wire) == 3U,
               "RTU coil response prefix layout mismatch");
_Static_assert(offsetof(struct modbus_rtu_read_coils_wire, data) == 3U,
               "RTU coil response data offset mismatch");
_Static_assert(sizeof(struct modbus_rtu_write_response_wire) == 8U,
               "RTU multiple-write response layout mismatch");
_Static_assert(sizeof(struct modbus_rtu_write_single_wire) == 8U,
               "RTU single-write layout mismatch");
_Static_assert(sizeof(struct modbus_rtu_exception_wire) == 5U,
               "RTU exception response layout mismatch");
_Static_assert(offsetof(struct modbus_rtu_exception_wire, crc) == 3U,
               "RTU exception CRC offset mismatch");
_Static_assert(sizeof(struct modbus_rtu_crc_wire) == 2U,
               "RTU CRC tail layout mismatch");
_Static_assert(sizeof(union modbus_rtu_buffer) == MODBUS_RTU_BUFFER_SIZE,
               "RTU buffer size mismatch");

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 计算 Modbus RTU CRC16。
/// @param data [in] 输入缓冲区；仅当 len 为 0 时才允许为 NULL。
/// @param len [in] 输入长度，单位为字节。
/// @return 以主机字节序表示的 16 位 CRC16 值。
uint16_t modbus_crc(const void *data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* _MODBUS_RTU_H_ */
