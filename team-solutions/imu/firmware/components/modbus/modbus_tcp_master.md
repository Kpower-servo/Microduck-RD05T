# Modbus TCP 主站接口

## 模块职责

`modbus_tcp_master.c/.h` 实现每 TCP 连接一个实例的单事务主站。它分配 Transaction ID，调用公共 TCP 编码器发送请求，使用 MBAP 长度重组响应，校验 Transaction ID、Unit ID、功能码、长度、byte count 和写回显，并以同步完成回调报告结果。

生产源依赖：`modbus.c`、`modbus_tcp.c`、`modbus_tcp_master.c`。该源包含 `modbus_rtu.h` 以复用公共协议定义，但 TCP 主站不需要链接 RTU CRC 实现。

## 配置和状态

```c
struct modbus_tcp_master_config
{
    uint32_t interval;
    void (*on_send)(const void *data, uint32_t len);
    void (*on_completion)(modbus_tcp_master_t self, error_t err);
    void (*on_disconnect)(modbus_tcp_master_t self, error_t error);
};
```

`on_send` 与 `on_disconnect` 必填，`on_completion` 可选。`interval` 仅为源兼容保留，TCP 不按间隔分帧，建议设置为 0。每个 socket/连接必须使用独立实例；对象内保存下一个和当前 Transaction ID、RX 长度、超时和 stopped 状态。

## 接口说明

| 接口 | 说明 | 关键返回值和状态 |
|---|---|---|
| `modbus_tcp_master_init` | 初始化或重新初始化实例 | `EINVAL`：空参数或缺少 send/disconnect；建立可用状态 |
| `modbus_tcp_master_create` | 分配并初始化实例 | `NULL`：失败 |
| `modbus_tcp_master_stop` | 取消事务、清空 RX 并进入 stopped | 不关闭 socket，不调用回调 |
| `modbus_tcp_master_delete` | 停止并释放动态实例 | 成功后句柄置 `NULL` |
| `modbus_tcp_master_execution` | 启动一个 TCP 请求 | `EINVAL`：描述符无效；`EBUSY`：已有事务；`ENODEV`：stopped |
| `modbus_tcp_master_on_recv` | 提交任意 TCP 字节块 | `EINVAL/EMSGSIZE`：致命流错误并通知断开 |
| `modbus_tcp_master_on_step` | 推进活动请求超时 | stopped 时返回 `ENODEV` |
| `modbus_tcp_master_buffer_size` | 查询 RX 剩余容量 | NULL、stopped 或满时为 0 |
| `modbus_tcp_master_buffer_addr` | 查询 RX 可写尾地址 | NULL、stopped 或满时为 `NULL` |

## 请求和 Transaction ID

`modbus_tcp_master_execution` 按值复制 `struct modbus_execute`，但 `data/read_data/write_data` 的存储仍由调用方借用到终态完成回调返回。普通功能码使用 `addr/len/data`；FC17 使用独立的读写字段。数量和地址溢出在发送前验证，当前配置缓冲装不下最大合法请求或响应时返回 `EINVAL`，不发送也不建立活动事务。

Transaction ID 初始为 1，每次成功建立请求后递增，`uint16_t` 到最大值后自然回绕。响应必须同时匹配当前 Transaction ID 和请求 Unit ID；无关响应被忽略。已经匹配但功能码、精确长度、byte count、寄存器奇偶字节数、回显地址或回显数量错误的响应以 `EINVAL` 终结当前请求。标准异常响应按公共异常映射结束请求。TCP Unit ID 0 不具有 RTU 广播语义；它只是一个可以由 TCP 从站 root 节点处理的普通 Unit ID。是否注册和如何服务 Unit ID 0 由从站配置决定。

```c
uint16_t registers[2] = {0};
struct modbus_execute execute = {
    .id = 1U,
    .cmd = MODBUS_READ_REGS,
    .timeout = 1000U,
    .addr = 0U,
    .len = 2U,
    .data = registers,
};
error_t error = modbus_tcp_master_execution(&master, &execute);
```

## 接收和超时

socket 收到任何分片后直接调用 `modbus_tcp_master_on_recv`，不按 packet 或 ADU 边界拆分。组件内部调用 `modbus_tcp_recv`，完整响应交给事务解析器；一个输入块可以完成多个 ADU，但只有匹配当前事务的 ADU 会改变完成状态。

周期调用 `modbus_tcp_master_on_step(self, elapsed_us)`，`elapsed_us` 与 `execute.timeout` 均以微秒（µs）为单位。`timeout == 0` 表示禁用超时。超时路径会先清除事务和 RX，再调用 `on_completion(self, ETIMEDOUT)`；完成回调可以启动下一请求，但不能对同一实例执行 init/stop/delete。

## 致命流错误和重连

Protocol ID 非零、Length 不在 `2..254` 或声明 ADU 超过 RX 容量会先清空实例并进入 stopped，再同步调用一次必填 `on_disconnect(self, EINVAL/EMSGSIZE)`。该回调不关闭 socket，也不能在回调内重初始化或删除对象。应用完成 socket 策略后，使用独立配置重新 `init` 才能继续；重连不复用旧的半帧。

`stop` 是静默取消，不调用 `on_disconnect` 或 `on_completion`。停止后所有 receive、timer 和 execution（除 init/delete）都应按 stopped 处理。

## DMA 直写和回调限制

`buffer_size/buffer_addr` 允许把 socket/DMA 字节直接写入 RX 尾部。写入完成后将完全相同的地址和长度传给 `on_recv`，指针在下一次 receive、timer、stop 或 execution 后失效。`on_send` 的帧地址只在回调期间有效，异步传输必须复制。

高层回调没有通用用户 `ctx`，且 `on_send` 没有 self 参数。多连接应用应使用每连接包装回调或传输层绑定当前实例。发送回调在状态提交后可以同步重入对应的 `on_recv`，其他同实例 API 不受支持。

## 约束

- 单实例 single-flight，不提供并发事务槽或请求队列。
- 组件不创建、关闭或重连 socket。
- TCP 主站 `stop` 后必须重新 `init`，不能直接 execution。
- TCP 主站不使用 RTU 的 `interval` 进行边界识别。
- 物理 socket、网络线程、连接超时和跨连接业务数据锁由应用提供。
