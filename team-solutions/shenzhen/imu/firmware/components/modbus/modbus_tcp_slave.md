# Modbus TCP 从站接口

## 模块职责

`modbus_tcp_slave.c/.h` 实现每 TCP 连接一个实例的从站。它按 MBAP Length 重组任意 TCP 字节流，按 Unit ID 查找公共节点，校验完整 PDU 后同步执行 `on_read/on_write`，再用原 Transaction ID 和 Unit ID 发送响应。socket 生命周期和连接策略由调用方负责。

生产源依赖：`modbus.c`、`modbus_tcp.c`、`modbus_tcp_slave.c`。

## 配置和对象

```c
struct modbus_tcp_slave_config
{
    void (*on_send)(const void *data, uint32_t len);
    void (*on_disconnect)(modbus_tcp_slave_t self, error_t error);
};
```

`on_send` 与 `on_disconnect` 必填。root Unit ID 0 的回调通过 `modbus_tcp_slave_create_node(self, 0, on_read, on_write)` 注册，与普通节点方式一致。每个已接受连接都应拥有独立 `struct modbus_tcp_slave`，不能多个连接共享同一个协议对象或同一个静态节点。

## 接口说明

| 接口 | 说明 | 关键返回值和状态 |
|---|---|---|
| `modbus_tcp_slave_init` | 初始化实例和 root | `EINVAL`：空参数或缺少 send/disconnect |
| `modbus_tcp_slave_create` | 分配并初始化实例 | `NULL`：失败 |
| `modbus_tcp_slave_stop` | 清空 RX、释放动态节点并进入 stopped | 不关闭 socket，不调用 disconnect |
| `modbus_tcp_slave_delete` | 停止并释放动态实例 | 成功后句柄置 `NULL` |
| `modbus_tcp_slave_on_recv` | 提交任意 TCP 字节块并处理完整 ADU | stopped 为 `ENODEV`；流错误为 `EINVAL/EMSGSIZE` |
| `modbus_tcp_slave_add_node` | 注册静态节点 | stopped 为 `ENODEV`，重复为 `EEXIST` |
| `modbus_tcp_slave_create_node` | 创建并注册动态节点 | stopped、无效或分配失败返回 `NULL` |
| `modbus_tcp_slave_remove_node` | 解绑但不释放节点 | stopped 为 `ENODEV` |
| `modbus_tcp_slave_delete_node` | 解绑并释放动态节点 | 静态节点为 `EPERM`，stopped 为 `ENODEV` |

## 初始化和节点注册

```c
struct modbus_tcp_slave slave;
struct modbus_slave node;
struct modbus_tcp_slave_config config = {
    .on_send = socket_send,
    .on_disconnect = protocol_disconnected,
};

modbus_tcp_slave_init(&slave, &config);
modbus_tcp_slave_create_node(&slave, 0U, unit_zero_read, unit_zero_write);
modbus_slave_node_init(&node, 1U, register_read, register_write);
modbus_tcp_slave_add_node(&slave, &node);
```

`modbus_tcp_slave_create_node` 对已有 root 的行为遵循公共节点层：id=0 时命中 root 哨兵，原地更新回调并返回 root。Unit ID 是完整 `uint8_t` 域；未注册 Unit ID 静默忽略。

## 接收与帧处理

应用把每次 socket `recv()` 得到的任意长度字节块传给 `modbus_tcp_slave_on_recv`。组件支持 MBAP 首部或 PDU 分片、多个粘连 ADU 以及一个输入块中连续处理多个完整帧，不使用 TCP packet 边界。

每个完整 ADU 依次检查 Protocol ID、Length、总长度、Unit ID、功能码、精确 PDU 长度、数量、地址范围、byte count 和线圈填充位，全部通过后才调用业务回调。FC0F、FC10、FC17 按地址递增逐项调用；FC17 先写后读，回调 `cmd` 保持 `MODBUS_READ_WRITE_REGS`。

### 多元素写入的非事务性

**FC0F / FC10 / FC17 的逐项回调不是原子事务。** 第 k 个元素写入失败时，前 k-1 个成功回调的外部副作用可能已生效且不会回滚。应对方案：

1. **幂等设计（推荐）**：将 `on_write` 设计为幂等——部分写入后重试不产生额外副作用。
2. **验证-提交分离**：在 `on_write` 内只做范围校验和缓存，批量提交由外层逻辑控制。
3. **快照恢复**：写入前保存旧值，失败后用快照恢复；仅适用于可回读的寄存器。

响应通过必填 `on_send` 同步输出，帧数据只在回调期间有效。底层异步发送必须复制响应；组件不处理 socket 发送错误。

## 致命错误和连接恢复

Protocol ID 非零、Length 不在 `2..254` 或声明 ADU 超过配置容量会清空 RX、释放/解绑节点并进入 stopped，再同步调用一次 `on_disconnect(self, EINVAL/EMSGSIZE)`。同一输入块中错误头之后的字节全部忽略。`on_disconnect` 只通知，不关闭 socket；回调返回前禁止 init/stop/delete/receive 或注册表操作。

socket 关闭由应用决定。要重用对象，必须在传输层完成连接策略后以独立外部配置重新 `modbus_tcp_slave_init`，并重新注册静态节点或创建动态节点。`stop` 和 `delete` 不会自动触发 `on_disconnect`。

## 并发和限制

- 每个 TCP 连接必须有独立实例和节点注册表。
- 不提供高层 RX 尾地址 API；需要 DMA 直写时可直接使用 `modbus_tcp_recv`，但需自行实现帧 handler 与业务分发。
- 同一实例不支持线程、任务或 ISR 并发。
- 回调没有通用 `ctx`，多连接映射由应用负责。
- 不创建、关闭、重连 socket，也不提供连接级超时。
- TCP 的协议边界由 MBAP Length 决定，不使用 RTU `interval`。
