# Modbus TCP 公共 MBAP 与字节流接口

## 模块职责

`modbus_tcp.c/.h` 是无状态的 TCP 公共层，提供 packed MBAP/PDU 线格式、`modbus_tcp_send` 发送编码和 `modbus_tcp_recv` 字节流重组。它不保存 socket、不创建连接、不管理 TCP 关闭/重连，也不执行任何业务回调；TCP 主站和从站在此层之上完成事务和 Unit ID 分发。

只使用本层时，生产源为 `modbus_tcp.c`；主站或从站还需要 `modbus.c` 及对应 variant 源。

## MBAP 和 ADU

`struct modbus_tcp_mbap_wire` 固定为 7 字节：

| 偏移 | 字段 | 线序或含义 |
|---:|---|---|
| 0 | `transaction_id` | 大端，请求和响应关联键 |
| 2 | `protocol_id` | 大端，必须为 `0x0000` |
| 4 | `length` | 大端，包含 Unit ID 和 PDU |
| 6 | `unit_id` | 单字节 Unit ID |

`Length` 合法范围为 `2..254`，完整 ADU 长度为 `6 + Length`。PDU 长度为 `1..253`，因此默认 `MODBUS_TCP_BUFFER_SIZE=260` 才能容纳标准最大 ADU。Protocol ID、Length 或容量错误会破坏流同步，不能通过滑动窗口寻找下一个可能的 MBAP。

`modbus_tcp.h` 同时公开以下 packed PDU 视图：读请求、单写请求/响应、多线圈写、多寄存器写、FC17 读写、线圈/寄存器读响应、多写响应和异常响应。所有 16 位字段使用大端端序宏；视图只在实际帧长度、数量和 byte count 校验通过后访问。

`union modbus_tcp_buffer` 的 `bytes` 成员拥有完整 ADU 存储，`mbap` 成员提供同一存储的 MBAP 视图。`union modbus_tcp_pdu_buffer` 仅表达 PDU 前缀和可变成员的布局，不会扩大最小 TCP 对象；局部 PDU 视图必须在长度校验后建立。

## `modbus_tcp_send`

原型：

```c
error_t modbus_tcp_send(void (*on_send)(const void *, uint32_t),
                        union modbus_tcp_buffer *tx_buffer,
                        uint16_t tid, uint8_t unit_id,
                        const uint8_t *pdu, uint32_t pdu_len);
```

调用方提供发送回调、输出 union、Transaction ID、Unit ID 和 PDU。函数先把 PDU 放到 MBAP 后方，再写入 MBAP，最后同步调用 `on_send(tx_buffer->bytes, 7 + pdu_len)`。

| 条件 | 返回值 | 是否调用发送回调 |
|---|---|---|
| `tx_buffer` 为空或 `pdu` 为空但长度非零 | `EINVAL` | 否 |
| `on_send` 为空 | `ENODEV` | 否 |
| PDU 长度为 0 或大于 253 | `EINVAL` | 否 |
| PDU 装不进配置容量 | `EMSGSIZE` | 否 |
| 参数有效 | 0 | 是 |

发送回调中的帧地址只在回调期间有效。异步 socket/DMA 必须复制帧到传输层自有缓冲后再返回；本函数不返回底层发送失败。

## `modbus_tcp_recv`

原型：

```c
error_t modbus_tcp_recv(union modbus_tcp_buffer *rx_buffer,
                        uint32_t *rx_length, uint32_t rx_size,
                        const void *data, uint32_t len,
                        void (*handler)(const union modbus_tcp_buffer *,
                                        uint32_t, void *),
                        void *ctx);
```

`rx_buffer` 和 `rx_length` 由调用方长期拥有。每次 socket `recv()` 得到的任意字节块都可以传入；函数支持首部分片、PDU 分片、粘包和一个输入块内的多个 ADU。完整帧同步交给 `handler(frame, frame_len, ctx)`，handler 返回后才会移动剩余尾部。`handler` 为 `NULL` 时仍会消费完整帧但不回调。

`rx_size` 必须大于 0 且不超过 `sizeof(union modbus_tcp_buffer)`；`*rx_length` 必须不超过 `rx_size`。`data == NULL` 仅在 `len == 0` 时允许。输入可以是当前 `&rx_buffer->bytes[*rx_length]` 尾地址，以提交已由 DMA 写入的字节；其他与 RX union 重叠的地址不受支持。

| 条件 | 返回值和状态 |
|---|---|
| 参数、容量或当前长度无效 | `EINVAL`，非法当前长度会清零 `rx_length` |
| Protocol ID 非 0 | `EINVAL`，清零累计长度 |
| Length 不在 `2..254` | `EINVAL`，清零累计长度 |
| 声明 ADU 超过 `rx_size` | `EMSGSIZE`，清零累计长度 |
| 完整帧尚未到齐 | 0，保留合法不完整尾部 |
| 所有输入处理完成 | 0 |

handler 收到的 frame 指针只在回调期间有效，不得保存、修改或在同一 RX union 上重入。公共重组器自身不会把错误升级为 socket 关闭；高层 TCP 主从站会在这些流级错误上进入 stopped 并通知 `on_disconnect`。

## 协议字段校验顺序

调用方若在本层之上解析 PDU，应按以下顺序执行：先确认 MBAP 已完整，再检查 Protocol ID、Length 和 ADU 总长度，之后检查功能码、精确 PDU 长度、数量派生 byte count、地址溢出和业务副作用。错误头之后的字节不得当作新的帧起点。

## 生命周期与并发

本层函数没有隐藏实例状态；状态完全由调用方提供的 `rx_buffer/rx_length` 保存。一个 `rx_buffer` 不能由多个线程、任务或 ISR 并发操作，调用方必须自行串行化。多个独立 buffer 可以并行使用。

## 限制

- 不创建、关闭、重连或探测 socket。
- 不提供事务超时、Transaction ID 分配或 Unit ID 注册。
- 不提供高层从站节点回调；handler 只提供完整帧和显式 `ctx`。
- 配置容量不能超过 260；小容量会拒绝声明长度合法但本地装不下的 ADU。
- MBAP `Length` 决定帧边界，TCP packet 边界不具有协议意义。

## TCP SIL 压力门禁

TCP 压力套件固定执行 `1,000,000,000` 次确定性输入，覆盖无约束随机流、随机分片、粘连 ADU、Protocol ID 替换与插入、quantity-derived byte count、Transaction ID 关联、主站响应分片、致命停止通知和重新初始化恢复。计入异常的输入必须在业务回调或完成提交前被 `EINVAL`、异常响应或关联拒绝检测；完整结果和硬件未验证项见 `SIL_REPORT.md`。
