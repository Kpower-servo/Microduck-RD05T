# CANopen 管理器（主站）

## 概述

`canopen_master` 在网络中充当 NMT 主站，主动发起 SDO 传输、发送 NMT 命令、监控远端节点状态。

头文件：`#include "canopen_master.h"`
源文件：`canopen_master.c`（需同时编译 `canopen.c`）

## 快速开始

```c
struct canopen_master master;
struct canopen_master_config config = {
    .sync_cob_id = 0x80U,
    .sdo_clients = sdo_channels,
    .sdo_client_count = 1U,
    .heartbeat_consumers = consumers,
    .heartbeat_consumer_count = 1U,
    .on_send = app_can_send,
    .on_sdo_complete = app_sdo_done,
};
error_t error = canopen_master_init(&master, &config);

// 启动异步 SDO 上传
struct canopen_sdo_transfer transfer = {
    .channel = 0U,
    .node_id = 1U,
    .index = 0x1000U,
    .subindex = 0U,
    .data = buffer,
    .data_len = 4U,
    .mode = CANOPEN_SDO_MODE_EXPEDITED,
};
canopen_master_sdo_upload(&master, &transfer);

// 主循环
while (1) {
    if (can_frame_received) {
        canopen_master_recv(&master, &rx_frame);
    }
    canopen_master_poll(&master, elapsed_us);
}
```

## API

### 生命周期

| 函数 | 说明 |
|------|------|
| `canopen_master_init(self, config)` | 静态初始化，接受任意内容 `self` |
| `canopen_master_create(config)` | 动态分配并初始化 |
| `canopen_master_delete(&self)` | 释放动态实例，句柄置 NULL |

与从站相同的生命周期模型：`init` 不读取旧内容，`config` 借用对象在实例生命周期内保持有效。

### 帧处理

| 函数 | 说明 |
|------|------|
| `canopen_master_recv(self, frame)` | 同步消费一帧 CAN 报文 |
| `canopen_master_poll(self, elapsed_us)` | 推进定时器、SDO 事务和节点监控 |
| `canopen_master_on_busoff(self)` | 处理 bus-off：全部 SDO 客户端事务以 `ENODEV` 完成 |

### NMT

| 函数 | 说明 |
|------|------|
| `canopen_master_nmt_send(self, node_id, command)` | 发送广播（node_id=0）或定向 NMT 命令 |

支持命令：Start、Stop、Pre-Op、Reset Node、Reset Communication。

### SDO 客户端

| 函数 | 说明 |
|------|------|
| `canopen_master_sdo_upload(self, &transfer)` | 启动异步 SDO 上传 |
| `canopen_master_sdo_download(self, &transfer)` | 启动异步 SDO 下载 |
| `canopen_master_sdo_abort(self, channel, code)` | 中止活动 SDO 事务 |

事务异步执行，完成/远端 Abort/本地 Abort/timeout 后通过 `on_sdo_complete` 通知。数据缓冲在完成前由调用方保持有效。`protocol_switch_threshold` 仅用于 block upload。

支持 expedited / segmented / block 模式，多通道配置（`CANOPEN_MASTER_SDO_CLIENT_MAX`）。timeout 自动清理后通道立即可重用。

### PDO

| 函数 | 说明 |
|------|------|
| `canopen_master_rpdo_request(self, pdo_number)` | 请求发送配置的 RPDO |

主站可配置 RPDO（发送）和 TPDO（接收远端），传输类型同从站侧。

### 状态查询与主动操作

| 函数 | 说明 |
|------|------|
| `canopen_master_node_state_get(self, node_id, &state)` | 查询远端节点状态 |
| `canopen_master_sync_send(self)` | 发送 SYNC 对象 |
| `canopen_master_time_send(self, timestamp_ms)` | 发送 TIME 对象 |

## 配置回调

| 回调 | 何时调用 | 必填 | 说明 |
|------|---------|:---:|------|
| `on_send` | 需要发送 CAN 帧时 | ✓ | 帧仅在回调期间有效 |
| `on_pdo` | PDO 生产或消费完成时 | | 可选 |
| `on_sdo_complete` | SDO 客户端事务完成/中止/超时时 | | 可立即启动下一笔 SDO；禁止生命周期操作 |
| `on_emcy` | 收到远端 EMCY 时 | | 状态通知 |
| `on_node_state` | 远端节点心跳/guarding 状态变化时 | | 状态通知 |
| `on_sync` | 收到 SYNC 帧时 | | 状态通知 |
| `on_time` | 收到 TIME 帧时 | | 状态通知 |

所有回调同步执行。`on_sdo_complete` 允许立即启动下一笔 SDO，是唯一允许在回调中调用业务 API 的例外。

## SDO 客户端

### 传输模式

与从站 SDO 服务端对应，支持全部三种模式：
- expedited：≤ 4 字节，单帧完成
- segmented：toggle bit 机制，支持任意长度
- block：INIT/SUB/END 序列，CRC-16 校验，窗口流控

### 事务管理

- 每通道同时最多一个活动事务，并发请求返回 `EBUSY`
- timeout 自动清理，完成回调中可立即启动下一笔
- bus-off 后全部事务以 `ENODEV` + `CANOPEN_ABORT_NONE` 完成
- 主动 Abort 发送 Abort 帧后释放通道
- Abort 身份校验：仅 index/subindex 精确匹配时取消事务

### 请求描述符

```c
struct canopen_sdo_transfer {
    uint8_t channel;                    // 零基通道号
    uint8_t node_id;                    // 目标节点
    uint16_t index;                     // OD 索引
    uint8_t subindex;                   // OD 子索引
    uint8_t *data;                      // 数据缓冲（借用，事务期间有效）
    uint32_t data_len;                  // 有效数据长度
    canopen_sdo_mode_t mode;            // 传输模式
    uint32_t protocol_switch_threshold; // 仅 block upload
};
```

## Heartbeat Consumer

- 基于配置表 + `0x1016` OD 管理
- 收到 boot-up `0x00` 只记录远端复位，不启动监控
- 收到第一帧非零 heartbeat 后启动超时计时
- 活动节点再次 boot-up 产生 `0x8130` EMCY
- timeout 产生 `0x8130` EMCY + 执行 0x1029:01 反应
- 零超时值禁用对应消费者槽

## Node/Life Guarding Consumer

- 与 heartbeat 消费者对同一 node-ID 互斥
- 首次 RTR 请求后启动生命保护计时
- 前一请求未收到响应时仍继续按保护时间发出 RTR
- 合法 toggle 响应到达时恢复监控

## EMCY Consumer

- 基于配置表和 `0x1028` OD 精确 COB-ID 匹配
- 支持标准帧和扩展帧
- 回调 node-ID 使用配置项的明确值，不从 COB-ID 猜测
- 有效项 COB-ID 修改遵循 disable → modify → enable 序列

## SYNC / TIME

- 可选生产者：通过 `sync_cob_id` / `time_cob_id` 配置使能
- 消费者：通过回调 `on_sync` / `on_time` 接收
- SYNC 支持 counter overflow `2..240`
- TIME 六字节格式（自 1984-01-01 起的毫秒数和天数）
