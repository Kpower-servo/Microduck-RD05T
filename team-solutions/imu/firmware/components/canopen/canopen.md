# CANopen 组件说明

## 综合概述

`canopen` 是一个完整的 **Classical CANopen CiA-301 v4.2.0** 协议栈实现，提供两个彼此独立的对象：

| 对象 | 角色 | 详细文档 |
|------|------|---------|
| `struct canopen_slave` | 受控设备（从站 / Controlled Device） | `canopen_slave.md` |
| `struct canopen_master` | 管理器（主站 / NMT Manager） | `canopen_master.md` |

两者不互相包含，各自独立编译，共用 `canopen.c` 内的编解码与协议算法。

### 文件结构

```
canopen/
├── canopen_config.h        # 编译期配置（断言模式、资源上限、子协议开关）
├── canopen_define.h        # 共享类型、枚举、结构、协议常量
├── canopen.h               # 聚合头 — 同时引入 slave + master
├── canopen_slave.h          # 受控设备公共 API（可独立引用）
├── canopen_master.h         # 管理器公共 API（可独立引用）
├── canopen.c               # 共享核心 — COB-ID、CRC、帧、计时、PDO
├── canopen_slave.c          # 受控设备实现
├── canopen_master.c         # 管理器实现
├── canopen_slave_305.h/.c   # [可选] CiA-305 LSS 从站
├── canopen_master_305.h/.c  # [可选] CiA-305 LSS 主站
├── canopen_slave_402.h/.c   # [可选] CiA-402 伺服 Profile
├── canopen_slave_302.h/.c   # [可选] CiA-302-3 程序下载
├── canopen_slave_401.h/.c   # [可选] CiA-401 I/O 模块 Profile
├── canopen_slave_406.h/.c   # [可选] CiA-406 编码器 Profile
├── canopen_slave_304.h/.c   # [可选] CiA-304 安全通信 (SRDO)
├── canopen.md               # 本说明（综合概述）
├── canopen_slave.md         # 受控设备详细说明
├── canopen_master.md        # 管理器详细说明
└── canopen_cia_protocols.md # CiA 子协议参考
```

### 快速开始

```c
// 仅需受控设备
#include "canopen_slave.h"

// 仅需管理器
#include "canopen_master.h"

// 同时使用（推荐）
#include "canopen.h"

// 按需引入子协议
#include "canopen_slave_305.h"   // LSS 从站
#include "canopen_slave_402.h"   // 伺服 Profile
```

编译需链接三个核心源文件：`canopen.c`、`canopen_slave.c`、`canopen_master.c`。子协议源文件按需加入 `canopen_slave_305.c` 等。每个头文件均可独立编译。

### 生命周期

静态对象由调用方声明并初始化，动态对象通过 `create/delete` 管理：

```c
// 受控设备
struct canopen_slave slave;
struct canopen_slave_config config = {
    .node_id = 1U,
    .identity = {.highest_subindex = 1U, .vendor_id = 1U},
    .on_send = app_can_send
};
error_t error = canopen_slave_init(&slave, &config);

// 管理器
struct canopen_master master;
struct canopen_master_config master_config = {.on_send = app_can_send};
canopen_master_init(&master, &master_config);
```

`init` 接受内容任意的 `self`，校验后清空并初始化。`config` 中的字符串和表是借用对象，在实例生命周期内保持有效。Reset Communication 从上电配置恢复通信参数。禁止在回调或活动 API 调用期间执行生命周期操作。

---

## 软件架构

### 分层结构

```
┌──────────────────────────────────────────────────────┐
│                   应用层                              │
│     on_od / on_pdo / on_nmt / on_emcy / on_send      │
├──────────┬───────────────────────┬───────────────────┤
│ canopen  │ canopen_slave.c       │ canopen_master.c  │
│ _402.c   │  ┌─ NMT 状态机        │  ┌─ NMT 主站      │
│ _302.c   │  ├─ OD 核心分派       │  ├─ SDO 客户端    │
│ _401.c   │  ├─ SDO 服务端        │  ├─ RPDO/TPDO     │
│ _406.c   │  ├─ TPDO / RPDO       │  ├─ EMCY 消费者   │
│ (OD级)   │  ├─ EMCY 生产者       │  ├─ HB 消费者     │
│          │  ├─ Heartbeat/保护    │  ├─ SYNC/TIME     │
│          │  └─ SYNC/TIME         │  └─ recv 分派     │
│          │  └─ recv 分派         │                   │
├──────────┴───────────────────────┴───────────────────┤
│              canopen.c（共享核心）                      │
│    COB-ID 校验 · CRC16 · 帧信封 · 计时 · PDO 映射     │
│    SDO 编解码 · SYNC/TIME 编解码                       │
├──────────────────────────────────────────────────────┤
│  canopen_config.h / canopen_define.h / canopen.h      │
└──────────────────────────────────────────────────────┘
```

三层职责：

| 层 | 文件 | 职责 |
|------|------|------|
| **应用层** | 用户回调 | 业务逻辑、OD 条目、CAN 帧收发 |
| **服务层** | `canopen_slave.c` / `canopen_master.c` + 子协议 | 协议状态机、帧路由、OD 分发 |
| **核心层** | `canopen.c` | 无状态的编解码和校验工具函数 |

### 帧接收路由（recv 分派）

从站侧的帧路由是全协议栈最核心的数据流路径。每一帧 CAN 报文进入 `canopen_slave_recv()` 后，按固定优先级线性匹配，**首次匹配即停止**：

```
CAN 帧
    │
    ├─ 报文封装校验（DLC、IDE、RTR）
    │
    ├─ NMT（COB-ID = 0x000）
    │   └─ 状态机跳转 / boot-up / bus-off 响应
    │
    ├─ SYNC（COB-ID 匹配 0x1005）
    │   └─ counter 推进 / PDO 触发 / 窗口管理
    │
    ├─ TIME（COB-ID 匹配 0x1012）
    │   └─ 六字节时间解码 → on_time 回调
    │
    ├─ EMCY 消费者（COB-ID 匹配 0x1028 表）
    │   └─ 错误历史记录 → on_emcy 回调
    │
    ├─ [LSS]（请求 COB-ID = 0x7E5）← 帧级子协议插入点
    │
    ├─ SDO 服务端（COB-ID = 0x580 + node_id）
    │   └─ expedited / segmented / block → OD 分派
    │
    ├─ RPDO（COB-ID 匹配 0x1400.. 配置）
    │   └─ 映射写入 OD / 未映射 → on_pdo
    │
    └─ 错误控制（COB-ID = 0x700 + node_id）
        └─ heartbeat / guarding 消费者
```

主站侧路由对称，差异仅在 SDO 客户端替代服务端，以及 NMT 管理器主动发送。

### 帧发送路径（send 路径）

从站内部所有需要发送 CAN 帧的路径（boot-up、heartbeat、EMCY、SDO 响应、PDO）都汇聚到同一个内部函数 `_canopen_slave_send()`：

```
NMT boot-up ──┐
heartbeat  ──┤
EMCY       ──┼──→ _canopen_slave_send(frame)
SDO 响应   ──┤       │
PDO        ──┤       ├─ 报文封装校验
TPDO 采样  ──┘       ├─ LSS 切换静默期间返回 EAGAIN
                     └─ self->config.on_send(self, frame) → CAN 驱动
```

LSS 响应和 SRDO 使用各自独立构造的帧进入同一发送出口，不改写 boot-up、heartbeat、SYNC 或 PDO 帧。LSS 激活的两段延迟期间禁止总线收发；安全看门狗继续计时，超时仍触发 STO。

### 对象字典路由

OD 访问（SDO 读写、PDO 映射读写、`canopen_slave_od_read/write`）统一走 `_canopen_core_od_query/read/write` 三个函数，内部按优先级认领：

```
OD 请求（index + subindex）
    │
    ├─ 核心认领（0x1000..0x1FFF 通信剖面）
    │   ├─ 0x1000/0x1001/0x1003（设备类型 / 错误 / 历史）
    │   ├─ 0x1005..0x100D（COB-ID / 保护时间 / 心跳）
    │   ├─ 0x1010/0x1011（存储 / 恢复 — 转发到 on_od）
    │   ├─ 0x1012..0x1019（TIME / SYNC / 心跳生产者 / 身份）
    │   ├─ 0x1028/0x1029（EMCY 消费者 / 错误行为）
    │   ├─ 0x1200..（SDO 服务端参数）
    │   ├─ 0x1400.. / 0x1600..（RPDO 通信/映射）
    │   └─ 0x1800.. / 0x1A00..（TPDO 通信/映射）
    │
    └─ on_od hook（应用层 + 子协议）
        ├─ canopen_402_od()  ← CiA-402 伺服对象
        ├─ canopen_302_od()  ← CiA-302-3 OTA 对象
        ├─ canopen_401_od()  ← CiA-401 I/O 对象
        ├─ canopen_406_od()  ← CiA-406 编码器对象
        └─ 应用自定义
```

每个回调返回 `CANOPEN_ABORT_NOT_EXIST` 表示未认领，继续传递到下一个处理函数。这是"责任链"模式，核心→子协议→应用依次尝试。

### 计时模型

整个协议栈只有一个计时入口：`poll(self, elapsed_us)`。应用层负责测量自上次调用以来的微秒数，协议栈内部按精度分类累积：

```
elapsed_us（微秒输入）
    │
    ├─ 微秒精度：SYNC 周期（保留周期余数）/ 窗口（到期关闭）
    ├─ 100μs 精度：TPDO 禁止时间 / EMCY 禁止时间（累加后 ÷100）
    └─ 毫秒精度：SDO 超时 / heartbeat / 保护时间 / 事件定时器（累加后 ÷1000）
```

超时计数器采用饱和累加（`_canopen_elapsed_add`）；SYNC 周期使用不溢出的模运算保留相位。单次大步进至多发送一个 SYNC，新窗口从实际交给发送回调时开始，不消耗本步中发送前的时间。

### 状态机总览

```
                  canopen_slave_init()
                        │
                  Initializing
                        │
                  首次 poll ──→ 发送 boot-up 0x00
                        │
                  Pre-operational
                   ╱    │    ╲
          NMT Start    │     NMT Stop
              ╱        │         ╲
      Operational      │       Stopped
           │           │           │
           └─── NMT Pre-Op ←──────┘
           │
    NMT Reset ──→ Reset Communication（恢复上电参数）
    NMT Reset ──→ Reset Node（复位应用）
```

| 状态 | NMT | SYNC | TIME | EMCY | SDO | PDO | LSS |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Initializing | ✓ | ✗ | ✗ | ✗ | ✗ | ✗ | ✗ |
| Pre-operational | ✓ | ✓* | ✓ | ✓ | ✓ | ✗ | ✓ |
| Operational | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| Stopped | ✓ | ✗ | ✗ | ✗ | ✗ | ✗ | ✓ |

\* SYNC 在 Pre-op 可收发但不触发 PDO

### 内存模型

所有对象采用**扁平嵌入**设计，无虚函数表、无动态派发、无 `void *ctx`：

```
struct canopen_slave
├── config                    ← 上电配置（Reset Communication 恢复源）
├── nmt_state / nmt_command   ← NMT 状态机
├── sdo_servers[N]            ← SDO 服务端通道（数组）
├── tpdos[N] / rpdos[N]       ← PDO 通道
├── emcy_history[N]           ← 错误历史
├── heartbeat_consumers[N]    ← heartbeat 消费者表
├── guarding_consumers[N]     ← guarding 消费者表
├── sync / time 状态
├── polling 计时器
├── [canopen_lss_slave lss]   ← 305 子协议（宏控制）
└── [canopen_safety safety]   ← 304 子协议（宏控制）
```

- **静态路径**：调用方在栈上声明 `struct canopen_slave slave`，调用 `canopen_slave_init(&slave, &config)`。零堆分配。
- **动态路径**：`canopen_slave_create(&config)` → `malloc` + `init`；`canopen_slave_delete(&slave)` → `free`。
- 数组大小全由 `canopen_config.h` 中的 `CANOPEN_XXX_MAX` 宏控制，编译期确定。

### 编译单元依赖图

```
canopen.h ──→ canopen_slave.h ──→ canopen_define.h ──→ canopen_config.h
          └─→ canopen_master.h ──┘

canopen.c           依赖: canopen.h + base.h
canopen_slave.c     依赖: canopen_slave.h + canopen.h + base.h
canopen_master.c    依赖: canopen_master.h + canopen.h + base.h

canopen_slave_305.c 依赖: canopen_slave_305.h + canopen.h
canopen_slave_402.c 依赖: canopen_slave_402.h + canopen.h
canopen_slave_302.c 依赖: canopen_slave_302.h + canopen.h
canopen_slave_401.c 依赖: canopen_slave_401.h + canopen.h
canopen_slave_406.c 依赖: canopen_slave_406.h + canopen.h
canopen_master_305.c 依赖: canopen_master_305.h + canopen.h
```

每个 `.c` 只有一个 `#include "自己的.h"` 和一个 `#include "canopen.h"`（聚合头），没有级联包含、没有隐式依赖。

---

## 共享协议设施

以下设施由 slave 和 master 共同使用，实现位于 `canopen.c`。

### CAN 帧契约

`recv` 同步消费 `struct canopen_frame`，帧指针仅在调用期间有效。入口校验 DLC `0..8`、IDE、RTR 和 ID 范围。固定多字节字段使用 `LE16/32_TO_CPU`，部分宽度字段使用 `U8_GET_FIELD/U8_SET_FIELD`。未知 COB-ID 被忽略，不产生副作用。

标准 11-bit COB-ID 执行 CiA-301 受限标识符检查：`0x000..0x07F`、`0x101..0x180`、`0x581..0x5FF`、`0x601..0x67F`、`0x6E0..0x6FF`、`0x701..0x7FF` 不可分配给普通通信对象。扩展帧 COB-ID 不套用 11-bit 受限表。

### 计时

`poll(self, elapsed_us)` 的输入单位是微秒。内部保存毫秒和 100 微秒余数：

- SYNC 周期和窗口：微秒
- TPDO/EMCY 禁止时间：100 微秒
- SDO 超时、heartbeat、保护时间、事件定时器：毫秒

CiA-304 的 `canopen_safety_poll(self, elapsed_us)` 零步无动作。第一帧等待时间与完整帧对看门狗独立，重复首帧不延后看门狗；接收超时采用 64 位微秒计数，可表示完整的 `uint32_t` 毫秒配置。发送周期保留余数，大步进合并为一对 SRDO。当前 SRDO 编码仅支持 1..5 字节应用数据，详见 `canopen_slave_304.md`。

CiA-305 的 `canopen_lss_slave_poll(self, elapsed_us)` 分开处理切换前、切换后两段等待。第一段到期调用 `on_set_baudrate` 实际切换，成功后重新等待完整第二段；先前过量时间不能抵扣。正延迟零步不推进，显式配置 0 延迟时允许下一次 `poll(0)` 立即执行。详见 `canopen_slave_305.md`。

使用完整从站时只调用 `canopen_slave_poll`，不要重复推进其嵌入的子模块。LSS 静默期间暂停普通通信调度，安全接收超时继续推进；恢复后的调用再处理普通收发和待发 SRDO。核心 `poll(0)` 仍允许处理 boot-up 等既有待执行事件，不能视为整个从站的无副作用接口。

### 对象字典

`on_od` 是应用 OD 的统一入口，操作类型为 QUERY / READ / WRITE / ABORT。核心优先认领 CiA-301 通信剖面对象（`0x1000..0x1FFF`），未认领对象进入应用 hook。核心直接实现 `0x1000`、`0x1001`、`0x1003`、`0x1005..0x100A`、`0x100C..0x100D`、`0x1012..0x1019`、`0x1028`、`0x1029`、SDO 服务端参数、RPDO/TPDO 通信与映射参数。

`0x1018` Vendor-ID 必填非零。`highest_subindex` 显式声明已实现子索引 `1..4`。`0x1010/0x1011` Store/Restore 由 `on_od` hook 实现。`0x1028` 仅在配置了 EMCY 消费者表时存在。`0x1003` 在错误历史为空时返回 `CANOPEN_ABORT_NO_DATA`。

### SDO

从站 SDO 服务端与主站 SDO 客户端均支持 expedited / segmented / block 上传下载，含 toggle、sequence、block window、CRC-16、timeout 和 Abort。零长度 DOMAIN、多配置通道、block 窗口部分 ACK 与缺失 sequence 重传、block upload 协议切换阈值。

从站未配置显式 SDO 服务端时自动建立默认通道。主站 SDO 异步启动，完成/超时/Abort 后通过 `on_sdo_complete` 通知。Abort 只有 index/subindex 精确匹配时才取消事务。无长度 download 使用 OD QUERY 长度作为精确边界。

### PDO 与 SYNC

TPDO 支持全部传输类型：0、1..240、252（SYNC 采样 + RTR）、253（RTR）、254/255（事件驱动）。RPDO 支持类型 0..240、254/255。映射总长度 ≤ 64 位。动态重映射按标准五步序列执行。

SYNC、TIME、EMCY 和 PDO 在有效时禁止直接修改 COB-ID 第 0..29 位。SYNC 支持 counter overflow `2..240`。`0x1005` bit31 为保留位。SYNC DLC 与 `0x1019` 不一致产生 `0x8240` EMCY；同步 PDO 超窗丢弃并产生 `0x8200` EMCY。

轮询先结算旧 SYNC 窗口，再执行本步产生的新 SYNC。新窗口在发送回调之前打开，支持对端同步返回 PDO；从站上一周期缓存的 RPDO 在该起点提交，本次发送回调内新收到的 RPDO 留到下一 SYNC。每步最多生成一个 SYNC，周期余数仍按实际经过时间保存。

### TIME 与 EMCY

TIME 使用 CiA-301 六字节格式（自 1984-01-01 起的毫秒数和天数）。EMCY 支持生产者/消费者、错误寄存器、预定义错误字段、禁止时间。错误历史 32 位值包含错误码、错误寄存器和厂商字节。首次 EMCY 不受禁止时间限制。错误码 `0x0000` 不写入历史。

### 回调与执行模型

所有回调同步执行。`on_send` 必填，帧仅在回调期间有效，允许同步交付到对端并接收其即时回复；`on_sdo_complete` 允许立即启动下一笔 SDO。其它未明确允许的同实例递归业务 API 和生命周期操作禁止。

---

## 子协议架构

CiA-301 之上的所有扩展（305 LSS、402 伺服、302-3 OTA 等）都按统一命名和挂载模式，核心改动最小化。

### 命名约定

```
canopen_<role>_<CiA-number>.h/.c

role:    slave  / master
number:  301    / 302 / 305 / 402 ...
```

| 文件 | 角色 | 标准 | 说明 |
|------|------|:---:|------|
| `canopen_slave_305.h/.c` | 从站 | CiA-305 | LSS 从站——被改 node-ID、被改波特率 |
| `canopen_master_305.h/.c` | 主站 | CiA-305 | LSS 主站——扫网、分配 ID、改波特率 |
| `canopen_slave_402.h/.c` | 从站 | CiA-402 | 伺服 PDS 状态机 + OD 回调 |
| `canopen_slave_302.h/.c` | 从站 | CiA-302-3 | OTA 程序下载（0x1F50/0x1F51） |
| `canopen_slave_401.h/.c` | 从站 | CiA-401 | I/O 模块 Profile |
| `canopen_slave_406.h/.c` | 从站 | CiA-406 | 编码器 Profile |
| `canopen_slave_304.h/.c` | 从站 | CiA-304 | 安全通信 SRDO（帧级） |

### 子协议分类

| 类型 | 判断标准 | 示例 | 是否需要改核心 |
|------|---------|------|:---:|
| **帧级子协议** | 使用新 COB-ID，不走 301 现有分派 | CiA-305 LSS（0x7E4/0x7E5）、CiA-304 SRDO | 是（增加分派入口） |
| **OD 级子协议** | 走现有 SDO/PDO 通道，仅扩展 OD 条目 | CiA-402 伺服、CiA-302-3 OTA、401/406 | **否** |

### 帧级子协议——核心改动（以 305 LSS 为例）

`CANOPEN_ENABLE_305` 控制从站内嵌的 `lss` 状态和核心调度。初始化后通过 `canopen_lss_slave_init_config` 配置硬件切换回调；接收分派先让 LSS 消费命令，再将独立的 LSS 响应送入发送出口。

普通发送出口在 `pending_baud` 期间返回 `EAGAIN`；轮询负责推进激活的两段等待，接收入口忽略静默期帧。启用 304 时安全计时仍继续。相关状态和分派均采用 `#if CANOPEN_ENABLE_305`，与 304 开关独立。具体接口和硬件迁移要求见 `canopen_slave_305.md`。

### OD 级子协议——零核心改动（以 402 为例）

不需要碰核心任何代码，在应用层注册 `on_od` 即可：

```c
// 应用层 init
canopen_slave_init(&slave, &config);    // 301 核心初始化
canopen_402_init(&slave);                // 402 初始化（写 0x6000.. 默认值）

// 链式 on_od
error_t app_od(canopen_slave_t self, struct canopen_od_request *req) {
    canopen_abort_code_t code = canopen_402_od(self, req);  // 402 先认领
    if (code != CANOPEN_ABORT_NOT_EXIST) return code;
    return my_custom_od(self, req);                          // 应用兜底
}
```

### 初始化顺序

```
canopen_slave_init()         ← 301 核心
    ↓
#ifdef CANOPEN_ENABLE_305
canopen_lss_slave_init()     ← 305 从站（帧级，核心自动调用）
#endif
    ↓
canopen_402_init()           ← 402 伺服（OD 级，应用层显式调用）
    ↓
应用自定义 init
```

帧级子协议由核心在 `canopen_slave_init()` 中自动调用 `_canopen_lss_slave_init()`；OD 级子协议由应用层在 init 后自行调用。宏关闭时，init 调用被预处理器移除。

### 编译开关清单

```c
// canopen_config.h
#define CANOPEN_ENABLE_305 0U    // CiA-305 LSS
#define CANOPEN_ENABLE_402 0U    // CiA-402 伺服 Profile
#define CANOPEN_ENABLE_302 0U    // CiA-302-3 程序下载
#define CANOPEN_ENABLE_401 0U    // CiA-401 I/O 模块
#define CANOPEN_ENABLE_406 0U    // CiA-406 编码器
#define CANOPEN_ENABLE_304 0U    // CiA-304 安全通信 (SRDO)
```

### 合规状态

内部门禁全部通过：C11 严格编译（GCC + Arm + Clang）、三种 assert 模式 SIL、1,000,000,000 帧确定性随机压力测试、UBSan 零 UB、公共头独立包含、资源上下限、大端宏分支、栈使用分析。CiA-301 v4.2.0 八个功能域逐条通过 SIL 验证。详见 `SIL_REPORT.md`。
