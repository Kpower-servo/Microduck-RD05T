# CANopen 受控设备（从站）

## 概述

`canopen_slave` 在网络中充当 CiA-301 从站节点，响应 NMT 命令、提供对象字典访问、生产和消费过程数据。

头文件：`#include "canopen_slave.h"`
源文件：`canopen_slave.c`（需同时编译 `canopen.c`）

## 快速开始

```c
struct canopen_slave slave;
struct canopen_slave_config config = {
    .node_id = 1U,
    .identity = {.highest_subindex = 1U, .vendor_id = 1U},
    .sync_cob_id = CANOPEN_SYNC_FLAG_PRODUCER | 0x80U,
    .emcy_cob_id = 0x81U,
    .on_send = app_can_send
};
error_t error = canopen_slave_init(&slave, &config);

// 主循环
while (1) {
    if (can_frame_received) {
        canopen_slave_recv(&slave, &rx_frame);
    }
    canopen_slave_poll(&slave, elapsed_us);
}
```

## API

### 生命周期

| 函数 | 说明 |
|------|------|
| `canopen_slave_init(self, config)` | 静态初始化，接受任意内容 `self` |
| `canopen_slave_create(config)` | 动态分配并初始化 |
| `canopen_slave_delete(&self)` | 释放动态实例，句柄置 NULL |

`init` 校验配置后清空整个对象，不读取旧内容。`config` 中的字符串和表是借用对象，在实例生命周期内保持有效。Reset Communication 从上电配置恢复通信参数，运行时 SDO 写入不修改 `config`。

### 帧处理

| 函数 | 说明 |
|------|------|
| `canopen_slave_recv(self, frame)` | 同步消费一帧 CAN 报文，帧指针仅在调用期间有效 |
| `canopen_slave_poll(self, elapsed_us)` | 推进定时器，elapsed_us 单位微秒 |
| `canopen_slave_on_busoff(self)` | 处理 bus-off：释放 SDO/PDO + 执行 0x1029:01 |

`recv` 按 NMT → SYNC → TIME → EMCY → SDO → PDO → 错误控制 顺序单次匹配即返回。DLC、IDE、RTR 在入口层校验。

### 对象字典

| 函数 | 说明 |
|------|------|
| `canopen_slave_od_read(self, index, subindex, data, &len)` | 通过 OD 路径读取对象 |
| `canopen_slave_od_write(self, index, subindex, data, len)` | 通过 OD 路径写入对象 |

与 SDO/PDO 使用同一路由，不建立第二套 OD 行为。核心优先认领通信剖面对象，未认领进入 `on_od` hook。

### 状态查询

| 函数 | 说明 |
|------|------|
| `canopen_slave_nmt_state_get(self)` | 返回当前 NMT 状态 |
| `canopen_slave_node_state_get(self, node_id, &state)` | 查询远端节点 heartbeat/guarding 状态，返回 true 表示已配置 |

### 主动操作

| 函数 | 说明 |
|------|------|
| `canopen_slave_tpdo_request(self, pdo_number)` | 请求发送配置的 TPDO（仅 Operational） |
| `canopen_slave_emcy_report(self, &emcy)` | 报告紧急事件，自动应用 0x1029 反应 |
| `canopen_slave_emcy_reset(self)` | 清除错误寄存器并发送 0x0000 重置码 |
| `canopen_slave_sync_send(self)` | 发送 SYNC 对象（需配置为生产者） |
| `canopen_slave_time_send(self, timestamp_ms)` | 发送 TIME 对象（需配置为生产者） |

## 配置回调

| 回调 | 何时调用 | 必填 | 说明 |
|------|---------|:---:|------|
| `on_send` | 需要发送 CAN 帧时 | ✓ | 帧仅在回调期间有效；允许同步向对端 recv 交付 |
| `on_od` | SDO/PDO 访问非核心 OD 对象时 | | 实现应用层对象字典 |
| `on_pdo` | PDO 生产或消费完成时 | | 未映射 PDO 必须通过此 hook 处理 |
| `on_nmt` | NMT 状态改变时 | | 状态通知 |
| `on_reset` | Reset Node 时 | | 请求应用复位；参数标志是否为 communication-only |
| `on_emcy` | 收到远端 EMCY 时 | | 消费者模式下触发 |
| `on_node_state` | 远端节点心跳/guarding 状态变化时 | | 状态通知 |
| `on_sync` | 收到 SYNC 帧时 | | 消费者模式下触发 |
| `on_time` | 收到 TIME 帧时 | | 消费者模式下触发 |

所有回调同步执行，借用数据仅在回调期间有效。禁止在回调中执行同实例生命周期操作。

## NMT 状态机

```
Initializing → Pre-operational → Operational
                              ↓
                           Stopped
```

- Initializing：仅处理 NMT。首次 `poll` 提交 Pre-operational → 发送 boot-up `0x00`
- Pre-operational：允许 SYNC、TIME、EMCY、SDO。禁止 PDO
- Operational：全部服务可用
- Stopped：释放活动 SDO（提交 OD ABORT，不发送 SDO Abort 帧）。清除 PDO/SYNC 暂存

支持命令：Start / Stop / Pre-Op / Reset Node / Reset Communication（广播 node-ID=0 支持）。

## SDO Server

默认通道：`0x600 + node-ID`（RX）/ `0x580 + node-ID`（TX）。可通过 `sdo_servers` 配置额外通道。

支持模式：
- expedited upload/download（≤ 4 字节）
- segmented upload/download（toggle bit、长度边界保护）
- block upload/download（INIT/SUB/END、CRC-16、窗口、序号重传）
- 协议切换阈值（block upload 切换为 expedited/segmented）

服务端超时自动发送 `0504 0000h` Abort 帧后释放事务。

## PDO

### TPDO（生产）

| 传输类型 | 行为 |
|-------------------|------|
| 0 | 同步非循环，请求后下一次 SYNC 发送 |
| 1..240 | 同步循环，按 SYNC 起始值偏移 |
| 252 | SYNC 后采样，收到 RTR 时发送缓存值 |
| 253 | 收到 RTR 后立即发送 |
| 254/255 | 事件驱动（事件定时器 + 禁止时间） |

### RPDO（消费）

支持 type 0..240（同步）、254/255（异步）。短帧产生 `0x8210` EMCY，超长帧处理有效部分并产生 `0x8220` EMCY。

### 动态重映射

标准五步序列：禁用 COB-ID → count=0 → 写映射 → count 非零 → 使能 COB-ID。重启用时验证映射属性、方向和位宽。

## EMCY Producer

- 8 字节格式：错误码 + 错误寄存器 + 厂商字节
- 禁止时间控制发送间隔
- 首次 EMCY 不受 inhibit 限制
- Stopped/inhibit 期间保留最近一条，恢复后延迟发送
- `emcy_report()` 根据错误寄存器位应用 0x1029 反应
- 错误码 `0x0000` 不写入历史
- COB-ID 无效时返回 `ENODEV`

## Heartbeat Producer

- 初始化后首次 `poll` 发送 boot-up `0x00`
- 此后按 `heartbeat_producer_ms` 周期发送当前 NMT 状态
- boot-up 重入保护：回调中收到新 NMT 不会覆盖

## Error Control Consumer

- heartbeat 消费者：基于配置表和 `0x1016` OD 管理；boot-up 不启动监控；超时产生 `0x8130` EMCY
- node/life guarding 消费者：与 heartbeat 对同一 node-ID 互斥；life guarding 首次合法 RTR 后启动
- 本地 heartbeat 生产者与 node guarding 互斥
