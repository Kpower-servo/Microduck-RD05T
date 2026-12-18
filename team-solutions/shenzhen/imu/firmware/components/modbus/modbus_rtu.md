# Modbus RTU 线格式与 CRC 接口

## 适用范围

本文描述 `modbus_rtu.h` 和 `modbus_rtu.c`。该子模块定义 RTU packed 线格式、配置容量对应的 `union modbus_rtu_buffer`，并提供标准 Modbus RTU CRC16。它不保存接收状态，不识别帧间隔，也不负责串口收发。

RTU 主站和从站都依赖本模块；只调用 `modbus_crc` 时只需编译 `modbus_rtu.c`。

## 线格式

`modbus_rtu.h` 在 `#pragma pack(push, 1)` 和 `#pragma pack(pop)` 之间声明固定和变长前缀：

| 视图 | 用途 | 关键字段 |
|---|---|---|
| `modbus_rtu_head_wire` | 通用前缀 | `id/cmd/addr` |
| `modbus_rtu_read_request_wire` | FC01/02/03/04 请求 | `addr/len/crc` |
| `modbus_rtu_write_multiple_registers_wire` | FC10 请求 | `addr/len/cnt/data[]` |
| `modbus_rtu_write_multiple_coils_wire` | FC0F 请求 | `addr/len/cnt/data[]` |
| `modbus_rtu_read_write_wire` | FC17 请求 | 读写地址、数量和 `data[]` |
| `modbus_rtu_read_registers_wire` | 寄存器读取响应 | `cnt/data[]` |
| `modbus_rtu_read_coils_wire` | 线圈读取响应 | `cnt/data[]` |
| `modbus_rtu_write_response_wire` | FC0F/FC10 回显 | `addr/len/crc` |
| `modbus_rtu_write_single_wire` | FC05/FC06 请求或回显 | `addr/data/crc` |
| `modbus_rtu_exception_wire` | 异常响应 | `error/crc` |

所有视图都与 `union modbus_rtu_buffer.bytes` 共享配置容量。头文件用 `_Static_assert` 固定尺寸和关键偏移；调用方不应把变长成员当作已经验证过的完整帧。访问任何视图前必须先由上层验证实际长度。

RTU 地址、数量和寄存器值使用大端线序；CRC 尾部使用小端线序。完整多字节字段使用 `CPU_TO_BE16/BE16_TO_CPU` 或 `CPU_TO_LE16/LE16_TO_CPU`。线圈打包位由上层通过 `base.h` 位字段宏处理。

## `modbus_crc`

原型：

```c
uint16_t modbus_crc(const void *data, uint16_t len);
```

参数 `data` 指向待计算的连续字节，`len` 是字节数；仅在 `len == 0` 时允许 `data == NULL`。返回主机端序的 CRC16 数值。构造 RTU 帧时，先对不含 CRC 的字节调用该函数，再把结果转换为 `CPU_TO_LE16` 写入最后两个字节；校验接收帧时对同样的有效载荷调用该函数并与 `LE16_TO_CPU` 后的线值比较。

```c
uint16_t crc = modbus_crc(frame, frame_length_without_crc);
```

CRC 算法中的字节组合不属于协议位字段提取，可以直接按算法实现；地址、功能码和数量等协议字段仍必须通过 packed 成员和端序宏访问。

## 缓冲和容量

`MODBUS_RTU_BUFFER_SIZE` 合法范围为 `8..65535`，默认 264。容量小于一个具体请求或响应的精确长度时，由主站在发送前或从站在接收分析时拒绝；协议数量本身合法并不保证在当前配置容量中可用。

配置容量对应的 union 直接嵌入 RTU 主站和从站对象。组件不保留调用方临时缓冲的视图，也不提供独立的 socket/UART 适配。

## 与 RTU 主从站的关系

- `modbus_rtu_master.c` 使用本模块的请求、响应和 CRC 视图，并由自己的 `interval` 定时器决定何时分析一帧。
- `modbus_rtu_slave.c` 使用本模块的请求、响应和 CRC 视图，在帧间隔到期后校验并执行请求。
- 本模块的 CRC 函数无状态、可重入；主从站对象本身仍不能并发访问。

## 限制

- 不配置波特率、奇偶校验、停止位、UART、RS-485 DE/RE 或 DMA。
- 不负责 Modbus Serial Line 的帧间静默时间；该时间由 RTU 主从站配置和调用方 `elapsed_us` 驱动。
- packed 结构只表达布局，不替代长度、数量、地址溢出、CRC 或填充位验证。
- `union modbus_rtu_buffer` 的活动容量由编译宏决定，所有编译该模块的 translation unit 必须保持宏一致。
