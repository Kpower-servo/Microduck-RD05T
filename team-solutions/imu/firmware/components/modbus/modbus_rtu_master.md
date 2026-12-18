# Modbus RTU 主站接口

## 模块职责

`modbus_rtu_master.c/.h` 实现单事务 RTU 主站。它构造九个已支持功能码的请求，调用同步 `on_send`，累积响应字节，在配置的帧间隔结束后校验 Slave ID、CRC、功能码、响应长度、byte count 和写回显，并通过可选 `on_completion` 报告终态。串口、DMA、帧间隔时钟和发送失败处理由调用方提供。

生产源依赖：`modbus.c`、`modbus_rtu.c`、`modbus_rtu_master.c`；include 路径需要 `Components/base` 和 `Components/modbus`。

## 配置与对象

```c
struct modbus_rtu_master_config
{
    uint32_t interval;
    void (*on_send)(const void *data, uint32_t len);
    void (*on_completion)(modbus_rtu_master_t self, error_t err);
};
```

`interval` 必须非零，单位由应用定义；`on_send` 必填，`on_completion` 可选。发送帧指针只在 `on_send` 调用期间有效，完成回调收到的 `err` 是 `0`、`ETIMEDOUT`、`EINVAL`、映射后的异常 errno 或其他协议错误。

静态对象声明为 `struct modbus_rtu_master` 并调用 `modbus_rtu_master_init`。动态路径使用 `modbus_rtu_master_create`，只对其返回值调用 `modbus_rtu_master_delete`。`init` 会清空完整对象并复制独立配置；重初始化必须在实例静止且没有回调、并发或 DMA 操作时执行。

## 接口说明

| 接口 | 说明 | 返回值和副作用 |
|---|---|---|
| `modbus_rtu_master_init` | 初始化或重新初始化实例 | `EINVAL`：空指针、零间隔或缺少发送回调；失败不修改对象 |
| `modbus_rtu_master_create` | 分配并初始化实例 | `NULL`：参数无效、初始化失败或分配失败 |
| `modbus_rtu_master_stop` | 静默取消活动请求并清空 RX/计时 | `EINVAL`：空实例；不调用完成回调 |
| `modbus_rtu_master_delete` | 停止并释放动态实例 | 成功后句柄置 `NULL` |
| `modbus_rtu_master_execution` | 启动一个请求 | `EINVAL`：描述符无效；`EBUSY`：已有请求 |
| `modbus_rtu_master_on_recv` | 提交接收字节 | 溢出返回 `EMSGSIZE`，可能终结当前事务 |
| `modbus_rtu_master_on_step` | 推进响应间隔和事务超时 | 间隔到期后分析当前帧；返回通常为 0 |
| `modbus_rtu_master_buffer_size` | 查询 RX 剩余容量 | 空或满返回 0 |
| `modbus_rtu_master_buffer_addr` | 查询 RX 可写尾地址 | 空或满返回 `NULL`，指针只短期有效 |

## 请求描述符

普通功能码填写 `id/cmd/timeout/addr/len/data`。读操作把结果写入 `data`；写操作在终态前读取且要求数组不变。FC17 必须填写 `read_addr/read_len/read_data` 和 `write_addr/write_len/write_data`，读数组在验证成功后写入，写数组在终态前保持有效且不变。描述符本身按值复制，嵌套指针不复制。

```c
uint16_t values[2] = {0};
struct modbus_execute execute = {
    .id = 1U,
    .cmd = MODBUS_READ_REGS,
    .timeout = 1000U,
    .addr = 0U,
    .len = 2U,
    .data = values,
};
error_t error = modbus_rtu_master_execution(&master, &execute);
```

ID `1..247` 用于单播。ID 0 是广播，只允许 FC05、FC06、FC0F、FC10；广播发送后立即成功完成，不等待响应。广播读和 FC17 返回 `EINVAL`。

## 接收、计时和完成

UART 中断或 DMA 完成后，把任意长度字节块传给 `modbus_rtu_master_on_recv`。每个非零块都会把帧间隔重新设置为 `config.interval`。周期调用 `modbus_rtu_master_on_step(self, elapsed_us)`，其中 `elapsed_us` 与 `interval`、`execute.timeout` 均以微秒（µs）为单位。只有间隔到期后才分析缓冲；错误 Slave ID 或 CRC 的帧被忽略，主站继续等待有效响应或请求超时。

一旦响应与当前 ID 关联，功能码、精确长度、数量派生字节数、线圈填充位和写回显错误会以 `EINVAL` 终结请求。标准异常响应通过 `modbus_exception_to_errno` 映射。终态路径先清除活动状态，再调用 `on_completion`，所以完成回调可以启动下一请求，但不能对同一实例执行生命周期操作。

## DMA 直写

调用 `buffer_size`、`buffer_addr` 获取当前 RX 尾部后，可让 DMA 直接写入该地址；DMA 完成后把完全相同的地址和长度传给 `on_recv`，组件不会再次复制。返回地址在下一次 receive、timer、stop 或 execution 后失效；其他重叠地址不受支持。

## 约束

- 同一实例 single-flight，活动事务期间再次 execution 返回 `EBUSY`。恢复路径：
  1. 等待 `on_completion` 回调（正常完成或错误），之后主站空闲；
  2. 超时自动终止：`on_step` 到期后自动清算并调用 `on_completion(self, ETIMEDOUT)`；
  3. 主动取消：`modbus_rtu_master_stop` 静默丢弃当前事务（不触发 on_completion），随后可启动新请求。
- 同一实例不支持线程、任务或 ISR 并发；调用方负责串行化。
- `on_send` 没有用户上下文，也没有发送错误返回值；多实例应用需要包装回调或外部映射。
- `stop` 静默取消，不保证完成回调；响应迟到后不会恢复已停止事务。
- 默认 264 字节 RTU 缓冲覆盖标准最大帧；更小容量可能拒绝协议数量合法的请求。
