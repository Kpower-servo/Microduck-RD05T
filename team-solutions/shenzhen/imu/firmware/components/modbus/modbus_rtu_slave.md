# Modbus RTU 从站接口

## 模块职责

`modbus_rtu_slave.c/.h` 实现以帧间静默定界的 RTU 从站。它累积 UART/DMA 字节，间隔到期后执行 CRC、长度、数量、地址范围、byte count 和线圈填充位校验，按 Slave ID 查找节点，调用同步业务回调并构造响应。物理串口和时钟由调用方驱动。

生产源依赖：`modbus.c`、`modbus_rtu.c`、`modbus_rtu_slave.c`。

## 配置和节点

`struct modbus_rtu_slave_config` 包含非零 `interval`（单位微秒）、必填 `on_send`，以及服务 RTU ID 0 root 的可选 `on_read/on_write`。每个普通 ID 通过 `modbus_slave_node_init` + `modbus_rtu_slave_add_node` 注册，或通过 `modbus_rtu_slave_create_node` 创建动态节点。

RTU 接受 ID `0..247`，`248..255` 返回 `EINVAL` 或被帧解析丢弃。ID 0 是广播 root：广播写执行但不响应，广播读和 FC17 不执行。未注册的单播 ID 静默忽略。

## 接口说明

| 接口 | 说明 | 返回值和副作用 |
|---|---|---|
| `modbus_rtu_slave_init` | 初始化实例和 root | `EINVAL`：空指针、零间隔或缺少发送回调 |
| `modbus_rtu_slave_create` | 分配并初始化实例 | `NULL`：失败 |
| `modbus_rtu_slave_stop` | 清空 RX、计时和节点链接 | 动态节点释放，静态节点解绑 |
| `modbus_rtu_slave_delete` | 停止并释放动态实例 | 成功后句柄置 `NULL` |
| `modbus_rtu_slave_on_recv` | 提交 UART/DMA 字节 | 超过剩余容量返回 `EINVAL` 并清空当前帧 |
| `modbus_rtu_slave_on_step` | 消耗自上次调用以来的微秒数（µs） | 到期后分析当前缓冲并清空 RX |
| `modbus_rtu_slave_add_node` | 注册静态节点 | `EEXIST`：owner/ID 冲突；ID 大于 247 返回 `EINVAL` |
| `modbus_rtu_slave_create_node` | 创建并注册动态节点 | `NULL`：无效、重复静态节点或分配失败 |
| `modbus_rtu_slave_remove_node` | 解绑但不释放节点 | 静态节点由应用继续拥有 |
| `modbus_rtu_slave_delete_node` | 解绑并释放动态节点 | 静态节点返回 `EPERM` |
| `modbus_rtu_slave_buffer_size` | 查询 RX 剩余容量 | 空或满返回 0 |
| `modbus_rtu_slave_buffer_addr` | 查询 RX 可写尾地址 | 空或满返回 `NULL` |

## 推荐调用顺序

```c
struct modbus_rtu_slave slave;
struct modbus_slave node;
struct modbus_rtu_slave_config config = {
    .interval = 4U, /* 帧间静默时间，微秒 */
    .on_send = serial_send,
    .on_read = NULL,
    .on_write = broadcast_write,
};

modbus_rtu_slave_init(&slave, &config);
modbus_slave_node_init(&node, 1U, register_read, register_write);
modbus_rtu_slave_add_node(&slave, &node);
```

应用持续把收到的任意块传给 `on_recv`，并周期调用 `on_step`，其 `elapsed_us` 参数为自上次调用以来经过的微秒数（µs）。每个非零接收块重置间隔；间隔未到期时 `on_step` 不解析；间隔到期后当前缓冲被视为一帧，分析结束后 RX 长度清零。

CRC 错误、截断帧、错误 ID、无效功能码或字段错误不会调用业务回调。非法单播功能码在包络合法时返回异常 `01`；业务回调直接返回 `modbus_exception_t`（0 = 成功），从站将其写入异常响应 PDU。

## 业务回调和副作用

节点回调收到调用期有效的 `struct modbus_message`。FC0F、FC10、FC17 在完整帧校验后按地址递增逐项调用；FC17 先执行全部写寄存器，再执行全部读寄存器，两个阶段的 `cmd` 都是 `MODBUS_READ_WRITE_REGS`。

### 多元素写入的非事务性

**FC0F / FC10 / FC17 的逐项回调不是原子事务。** 第 k 个元素写入失败时，前 k-1 个成功回调的外部副作用可能已生效且不会回滚。应对方案：

1. **幂等设计（推荐）**：将 `on_write` 设计为幂等操作——部分写入后重试不产生额外副作用。
2. **验证-提交分离**：在 `on_write` 内只做范围校验和缓存，在独立的外层逻辑（如请求结束后统一检查）中批量提交硬件写入。
3. **加锁/快照**：写入前保存旧值快照，失败后用快照恢复；只对支持回读的寄存器可行。

`on_send` 接收的响应缓冲只在同步回调期间有效；底层如果异步发送，必须先复制到自己的传输缓冲。

## DMA 和生命周期

可用 `buffer_addr` 让 DMA 直接写入实例 RX 尾部，然后把相同地址和实际长度传给 `on_recv`。返回地址在下一次 receive、step、stop、节点注册或状态变化后失效。

`stop` 会释放动态节点并解绑静态节点；恢复服务时必须重新注册静态节点、重新创建动态节点。`init`、`stop`、`delete` 只能在实例静止且不在回调内执行。

## 约束

- RTU 从站不自动识别无帧间隔的两个粘连 ADU；调用方必须提供真实 Modbus Serial Line 静默时间。
- 同一实例不支持线程、任务或 ISR 并发。
- 组件不配置 UART、RS-485 DE/RE、波特率、校验位、DMA 或定时器。
- 广播写无响应，广播读和 FC17 不执行。
- 默认 264 字节缓冲可覆盖标准最大帧，小缓冲可能拒绝合法数量。
