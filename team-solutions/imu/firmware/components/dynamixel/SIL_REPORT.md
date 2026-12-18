# dynamixel 验证报告

## 当前修订：波特率枚举化为唯一真源

日期：2026-11-01（Asia/Shanghai）。本节记录当前修订；后续章节是历史结果，不能代替本节验证。

### 背景

`config.baud` 原本是 `uint32_t` bps 数值，语义为「0 表示禁用，其余至少 9600」。这带来三个问题：
一是速率集合开放，广播 Ping 时隙宽度必须在每次排程时做 `140 × 1e6 / baud` 除法；
二是调用方需要自行维护「控制表波特率编码 → bps」的映射表；
三是 bps 数值与控制表编码之间需要一个反查，而反查只能在运行期遍历比较。

本轮把波特率集合收敛为封闭的 8 项并改为枚举。协议内部以枚举值直接作为查表下标，
Flash 与控制表都存枚举编码，全链路不再出现 bps 数值的反向推导。

### 公开 API 变更

| 项目 | 旧 | 新 |
|---|---|---|
| `struct dynamixel_config.baud` | `uint32_t`（bps 数值，0 表示禁用） | `dynamixel_baud_t`（枚举） |
| 新增类型 | — | `dynamixel_baud_t`：8 个速率枚举 + `DYNAMIXEL_BAUD_DISABLED` |
| 新增常量 | — | `DYNAMIXEL_BAUD_RATE_COUNT`（8） |
| 新增函数 | — | `dynamixel_baud_rate()`：枚举 → bps |
| 删除常量 | `DYNAMIXEL_BAUD_MIN` | —（速率集合封闭，不再需要下限校验） |

枚举数值与 DYNAMIXEL 控制表波特率编码逐位一致（0=9600 … 7=4500000），调用方可将控制表写入的
编码直接用作枚举值。`dynamixel_init()` 改为拒绝枚举范围外的取值。

bps 数值只存在于组件内部的一张表，通过 `dynamixel_baud_rate()` 出口，用于配置物理 UART；
协议内部不需要它。

### 变更

- `dynamixel_define.h`：新增 `dynamixel_baud_t` 枚举与 `DYNAMIXEL_BAUD_RATE_COUNT`；
  `struct dynamixel_config.baud` 改为枚举类型；移除 `DYNAMIXEL_BAUD_MIN`。
- `dynamixel.c`：新增两张常量表 `_dynamixel_baud_bps[]`（枚举 → bps）与
  `_dynamixel_baud_wire_us[]`（枚举 → 14 字节状态包 8N1 线上时间），均放在文件级常量区；
  两表都覆盖 `DYNAMIXEL_BAUD_DISABLED` 位，该位为 0。
- `_dynamixel_ping_slot_us()` 改为直接以 `config.baud` 作下标查表，取代原来的运行期除法
  与 guard 门限宏 `_DYNAMIXEL_PING_GUARD_BAUD`；禁用位由表值 0 表示，无需额外分支。
- `_dynamixel_ping_delay_us()` 改为 64 位比较后按上限截断，取代 `budget_us / slot_count` 除法。
  乘加在 64 位中完成，避免 32 位回绕。
- `dynamixel_init()` 校验 baud 枚举范围。这是组件的公开边界，配置校验是它的职责。
- 内部辅助函数不再重复校验入参：`dynamixel_baud_rate()` 已移除，查表不再带上界判断，
  内部 helper 信任 `dynamixel_init()` 已验证的配置。
- `dynamixel.h`、`dynamixel.md`、`AGENTS.md`：同步时隙模型与波特率集合说明。

### 除法消除的量化证据

以 ARM GCC 14.3.1 `-Os -DDYNAMIXEL_BUFFER_SIZE=320U` 编译 `dynamixel.c`：

| 版本 | `udiv`/`sdiv` 指令数 | text |
|---|---:|---:|
| 修订前（`b9b0c4e`） | 1 | 5143 B |
| 枚举化后 | 0 | 5272 B |
| 枚举直接索引 + 公开表 | 0 | 5252 B |

组件目标码中已无任何除法指令；`dynamixel_define.h` 与 `dynamixel.h` 独立编译通过，
不引入新的编译期除法残留。

### 验证

- SIL 主测试 29/29，含 2×10⁹ 随机接收与 10⁹ 异常注入（`injected == detected`、`missed == 0`）。
- Fast 独立回归 3/3（assert 模式 0/1/2，UBSan trap）。
- 协议边界矩阵 3 断言模式 × 3 缓冲容量 9/9（UBSan trap）。
- 公开头文件独立编译 27/27（3 断言模式 × 3 容量 × 3 头文件）。
- 官方 ROBOTIS C++/Python SDK 互操作全通过（六个 Sync/Bulk 指令类）。
- 独立模型保留除法公式：SIL 侧仍按 `ceil(140 × 1e6 / bps)` 自行计算期望时隙，
  与组件的查表结果交叉验证，表值本身处于被测状态。
- 新增覆盖：波特率表逐项比对 SIL 内硬编码的期望速率，防止「公式一致但数值错误」；
  全部 8 个速率的时隙宽度逐项比对独立模型；波特率枚举范围校验
  （9 与 255 拒绝、9600 与 4500000 接受、DISABLED 接受）。
- ARM 严格编译（`-Wall -Wextra -Werror -Wpedantic`）通过；App 与组件联合链接的完整镜像
  除法指令数为 0。

### 边界约定

组件只在两处校验入参：空指针（`DYNAMIXEL_ASSERT`）与 `dynamixel_init()` 的配置校验。
除此之外，任何调用的参数有效性都由调用者负责：内部辅助函数信任 `dynamixel_init()`
已验证的配置，查表不做上界判断。这与 `AGENTS.md` 的规定一致——外部协议数据必须被安全
拒绝，而内部 API 误用是调用者的责任，不需要额外的运行期分支。

### 兼容性说明

`dynamixel_baud_t` 是 C 枚举，其底层整型宽度由实现决定；`struct dynamixel_config` 中
`baud` 字段因此从 4 字节变为枚举宽度。使用 `dynamixel_config` 的调用方需重新编译。

---

## 历史修订：可读性收敛（命名常量、共享校验、接收阶段图与集成示例）

日期：2026-11-01（Asia/Shanghai）。以下为历史结果，不能代替上节验证。

### 背景

组读/组写四个 handler 各自重复成员查重位图与地址范围校验，Fast 段的 4/12 字节开销以魔数散落，
接收主循环的阶段关系与公开 API 的接入顺序需要读完整实现才能拼出来。本轮只做可读性与易用性收敛，
不改变任何协议行为、结构体布局或公开 API 形状。

### 变更

- 新增 `_dynamixel_member_mark()`：集中 4 处成员 ID 查重位图（`id >> 3`、`id & 7`），
  调用点不再各自维护 `byte`/`bit` 局部变量。
- 新增 `_dynamixel_range_valid()`：集中 5 处「长度非零且地址窗口不越界」校验
  （普通 Read、Sync Read、Sync Write、Bulk Read、Bulk Write）。
- 新增 `DYNAMIXEL_FAST_SEGMENT_OVERHEAD`（段 error+ID+CRC）与 `DYNAMIXEL_FAST_FIRST_OVERHEAD`
  （再加前缀与指令），替换 4 处 4U/12U 魔数；普通状态包本已使用 `sizeof(...)`，无需改动。
- `_dynamixel_analysis()` 注释扩展为六阶段图：排空、定位帧头、Fast/广播快速路径、
  长度与 ID 校验、外部帧跳过、CRC 与去填充分发，并写明 offset 只前进、残片统一搬移一次。
- `dynamixel.h` 顶部增加最小接入示例（静态实例 + config + `on_step`/`on_recv` 顺序）。
- `struct dynamixel` 标注 app-readable 字段（`id`、`instruction`、`member_index`、`pending`、`config`），
  其余字段声明为私有的协议状态。

### 验证

- SIL 主测试 29/29，含 2×10⁹ 压力（`injected == detected`、`missed == 0`）。
- Fast 独立回归 3/3、协议边界 3 断言 × 3 容量 9/9（UBSan trap）、公开头文件独立编译 27/27。
- `arm-none-eabi-gcc` `-Wall -Wextra -Werror -Wpedantic` 编译组件与 `App/User/dynamixel_slave.c` 通过。

## 上一修订：读写请求字段名统一为 `addr`/`length`

日期：2026-10-31（Asia/Shanghai）。本节记录当前修订；后续章节是历史结果，不能代替本节验证。

### 背景

`struct dynamixel_write` 在写回调合并时把字段改名为 `addr`/`length`，并用两处匿名 union
保留了 `address`/`len` 别名，供尚未迁移的调用方过渡；随后新增的 `struct dynamixel_read`
又使用了裸字段 `address`/`len`，于是同一组件的读写描述符出现两套命名。当前受支持调用方
`App/User/dynamixel_slave.c` 已完成迁移，别名不再有引用者。

### 变更

- `struct dynamixel_write`：删除 `addr`/`address` 与 `length`/`len` 两处 union 别名，保留裸字段 `addr`、`length`。
- `struct dynamixel_read`：`address` → `addr`，`len` → `length`，与写描述符一致。
- 组件 `_dynamixel_read()` 的读请求初始化、SIL 五处回调夹具（benchmark/sdk_bridge/test_fast/test_main/test_protocol）、
  `dynamixel.md` 以及 `App/User/dynamixel_slave.c` 的读写两个回调同步改名。

### 等价性论证

字段重命名不改变结构体布局：union 别名与裸字段同为 `uint16_t` 且位于同一偏移，删除别名后
`addr`/`length`/`data` 的相对顺序与对齐不变，因此 ABI 与协议行为不变；组件内部、SIL 夹具与
应用调用方均按同一套名字重写，不存在语义漂移。验证见下，全部复用既有矩阵，未新增或删减断言。

### 验证

- SIL 主测试 29/29，含 2×10⁹ 压力（随机分块与异常注入 `injected == detected`、`missed == 0`）。
- Fast 独立回归 3/3、协议边界 3 断言 × 3 容量 9/9（UBSan trap）、公开头文件独立编译 27/27。
- `arm-none-eabi-gcc` `-Wall -Wextra -Werror -Wpedantic` 编译组件与 `App/User/dynamixel_slave.c` 通过。
- 应用层 host 桩整包比对（含 CRC）27 项全 PASS，逐字节结果与改名前的基线一致。

## 上一修订：广播静默与 Ping 延迟上限缺陷修复

日期：2026-10-14（Asia/Shanghai）。本节记录当前修订；后续章节是历史结果，不能代替本节验证。

### 背景

上一轮仅做了「与官方 SDK 一致性」核对，结论为无偏差。本轮改为审查组件自身状态机的对抗性场景，用临时探针（`#include "dynamixel.c"` 直达文件私有函数，用后已删除）实证出两个 SIL 覆盖盲区内的真实缺陷。两者均为**代码与既有文档契约不符**，非新增功能。

### 缺陷 1：畸形广播 status 帧可把从站长期打成静默

- **根因**：`_dynamixel_analysis` 的 broadcast-status 快速路径按声明长度排空且不做 CRC 校验。当 `length` 被破坏为极大值时，`rx_skip` 被置为约 65530；`dynamixel_on_recv` 开头逐字节丢弃这些字节，而每次收到字节都会把 `timeout_us` 重置为 `config.timeout`，导致 deadline 永远不到期。
- **实证（修复前）**：探针以 12 字节帧 `FF FF FD 00 FE FF FF 55` 制造 `rx_skip=65530`，随后持续每 5 ms 滴入 1 字节；200 次后 `rx_skip` 仍剩 65330，此时送入完全合法的本机单播 Ping，`on_send` 调用 **0 次**，从站被静默丢弃。
- **违反的既有契约**：`AGENTS.md` 时序规则已声明「所有未完成接收状态共用 `config.timeout` 作为唯一 deadline」，代码此前并未做到。
- **修复**：`dynamixel_on_recv` 末尾按状态分派——排空状态下若 deadline 已armed 则保持不动（不重置），仅在 `timeout_us == 0` 时补装；其余未完成状态维持原有的每次重置。`dynamixel_on_step` 既有逻辑在 deadline 归零时执行 `_dynamixel_analysis(self, true)` 并清零 `index`/`rx_skip`，因此排空必然被放弃。
- **未采用的修法**：收紧声明长度上限。合法 Fast 聚合包长度可达 `1 + count * (length + 4)`，远超 `DYNAMIXEL_BUFFER_SIZE`，按 buffer 收紧会破坏真包，故只修复 deadline 语义。
- **修复后实测**：同一攻击序列下排空在第 4 次滴字节即被放弃（修复前为「永不」），合法 Ping 正常回包 1 次。

### 缺陷 2：`DYNAMIXEL_BACKOFF_MAX_US` 名义上限可被时隙累加突破

- **根因**：`_dynamixel_ping_delay_us` 的无除法快速路径直接返回 `base_us + slot_count * slot_us`，无任何钳位；而 `dynamixel_config.h` 与函数 `@return` 均声称结果已被 cap。
- **实证（修复前）**：`return_delay_us = 4500000` + `baud = 1000000`（`slot_us` 塌缩为 3000 guard）+ `id = 0`（排第 252 个时隙）→ `pending_us = 5256000`，超名义上限 750000 us，实测等待 5.3 s 才发包。
- **修复**：快速路径增加 `base_us > (DYNAMIXEL_BACKOFF_MAX_US - span_us)` 判据并返回 cap。该路径下 `slot_count <= DYNAMIXEL_ID_MAX`、`slot_us <= BACKOFF_MAX_US / DYNAMIXEL_ID_MAX`，故 `span_us` 不溢出、减法不下溢；两处生产调用点均传入经 `MIN` 约束的 `broadcast_base_us`。
- **修复后实测**：`pending_us` 恰为 4500000，实测 4.5 s 发出。

### 新增回归

`SIL/test_protocol.c` 增加两项，并入既有矩阵（容量 >= 32 时执行）：

- `broadcast_drain_deadline`：复现完整攻击序列，断言持续流量下排空被放弃，且放弃后从站能正常应答合法 Ping（回包长度 14）。
- `ping_delay_cap`：以饱和 `return_delay_us` 驱动广播 Ping，断言 `pending_us <= DYNAMIXEL_BACKOFF_MAX_US`，且调度器在上限内完成发送。

`AGENTS.md` 同步补录这两条时序规则与回归要求。

### 验证结果

| 检查 | 结果 |
|---|---|
| 主 SIL（assert=1） | **29/29 PASS**，两类各 1,000,000,000 轮确定性压力（随机分块 10 亿输入 / 20 亿次调用；异常注入 injected=detected=1,000,000,000、missed=0） |
| Fast 独立回归（assert 0/1/2，UBSan trap） | **3/3 PASS** |
| 协议边界矩阵（assert 0/1/2 x 容量 11/256/65542，UBSan trap） | **9/9 PASS**，每组含 2 项新增回归 |
| 公开头文件独立编译（3 头 x 3 断言 x 3 容量） | **27/27 PASS** |
| 固定版本 ROBOTIS Python/C++ SDK 联调 | **PASS**（六类 Sync/Bulk 全覆盖，含 404 字节聚合与裸载荷嵌套指令不误执行） |
| 实例体积 | **1512 B**（64 位主机，容量 256），与缺陷修复前一致，未新增字段 |

### 残余风险

- 两项修复均改变既有边界行为：排空期间若总线在 `config.timeout` 内持续有合法字节，排空会被提前放弃。正常总线下 `config.timeout`（毫秒级）远大于一个 14 字节帧的传输时间，故不影响正常流量；`timeout = 0` 仍为文档声明的「禁用清理」，行为不变。
- Ping ID 0 排程与低波特率时隙仍是软件模型，未做真机测量（沿承既有边界）。

---

## 前次修订：删除布局兼容死字段、延迟基数统一与结构可读性整理

日期：2026-10-09（Asia/Shanghai）。以下章节为历史结果，已被上一节取代。

### 变更内容

- 删除 `struct dynamixel` 中全部零引用布局兼容字段：`message_buffer`、`has_request`、`reply_allowed`、`reply_enable`、`broadcast_member_count`、`rx_idle_us`、`rx_idle_gap_us`、`ping_delay_us`、`byte_time_us`、`fast_timeout_us`。全库 grep 证实这些字段无任何运行时访问（dji 组件的同名字段属于其自身实例，不受影响）。单实例缩小约 344 B（320 容量、64 位主机实测 1856 -> 1512；32 位目标约 1836 -> 1492）。此前"操作回调"重构已声明结构布局不兼容、全部调用方必须整体重新编译，本次删除延续该契约。
- 组读与 Fast 首成员的延迟基数由截断的 `broadcast_base_us` 改为不截断的 `config.return_delay_us`，与单播回复一致；`broadcast_base_us` 仅保留为广播 Ping 时隙的饱和基数。仅当 `return_delay_us > DYNAMIXEL_BACKOFF_MAX_US`（4.5 s）时该行为可观察。
- `_dynamixel_ping_slot_us` 与 `dynamixel_init` 的手写三目改为 base.h `MAX`/`MIN` 宏，行为等价。
- 结构可读性整理（外部行为不变）：`_dynamixel_analysis` 中外国帧跳过与广播重锚块抽为 `_dynamixel_skip_foreign`（146 行降至约 120 行，最深嵌套 5 层降为 3 层）；新增 `_dynamixel_ping_slot_of` 消除三处重复的 Ping 时隙序号换算（3 个生产调用点，满足短函数复用门）；`_dynamixel_status_reply`、`_dynamixel_fast_reply`、`_dynamixel_fast_recv`、`_dynamixel_analysis` 的函数文档补充阶段结构 `@note`。
- `dynamixel.md` 补充：RX 缓冲填满时丢弃最旧 1 字节的滑动策略；位图索引 `id >> 3U` / `id & 7U` 的模块边界约定；容量章节的实例体积更新；新增"实例状态字段的所有权"表，列出每个实例字段组的唯一写者与触发条件。
- 新增模块级 `dynamixel/AGENTS.md`，收录协议合规边界、时序规则、SIL 回归矩阵与模块约定，补齐根规范的组件目录要求。

### 验证结果

| 检查 | 结果 |
|---|---|
| 主 SIL（assert=1） | **29/29 PASS**，含两类各 1,000,000,000 轮确定性压力（随机分块 10 亿输入 / 20 亿次调用；异常注入 injected=detected=1,000,000,000、missed=0） |
| Fast 独立回归（assert 0/1/2，UBSan trap） | **3/3 PASS** |
| 协议边界矩阵（assert 0/1/2 × 容量 11/256/65542，UBSan trap） | **9/9 PASS** |
| 公开头文件独立编译（3 头 × 3 断言 × 3 容量） | **27/27 PASS** |
| 固定版本 ROBOTIS Python/C++ SDK 联调 | **PASS** |
| 主机 GCC 13.1 严格编译（-Wall -Wextra -Werror -Wpedantic -O2，3 断言 × 4 容量 11/256/320/65542） | **12/12 PASS** |
| ARM GCC 15.2.1 Cortex-M4 hard-float 严格编译（同矩阵） | **12/12 PASS** |
| clang 22.1.8 严格编译（默认容量） | **PASS** |
| 性能对照（同机 GCC16.1 O3，HEAD 与工作区各跑一遍，checksum 一致） | 10 场景全部 ±3% 噪声带内，**零回退** |
| 死字段残留（全库 rg） | **零残留**（dji 组件同名字段为独立实例字段） |
| `git diff --check` | **PASS** |

### 残余风险

- Ping ID0 排程与低波特率时隙仍是软件模型，未做真机测量（沿承上轮边界）。
- 组件外的产品调用方（IMU 工程的 `App/User/dynamixel_slave.c`）需按新布局整体重新编译，其旧字段 `address/len` 迁移仍待完成。

---

## 前次修订：Ping 时隙、前驱顺序与内存视图整理

日期：2026-09-27（Asia/Shanghai）。本节记录当前修订；后续章节是历史结果，不能代替本节验证。

### 当前实现

- baud 只参与广播 Ping 时隙：以固定 14 字节状态包的 8N1 线上时间向上取整，并与 `DYNAMIXEL_GUARD_US` 取较大值。默认 guard 为 3000 us 时，baud ≥ 46667 bps 直接使用 guard、跳过运行时除法；更低 baud 才计算线上时间。Sync/Bulk 首成员使用本机 RDT，后继只在请求列表的直接前驱完整响应后放行；Fast 后继只在前驱段 CRC 验证后放行。
- 接收残片、Fast 前驱和剩余流统一使用 `config.timeout`；删除独立 RX 空闲计时和 Fast 整链超时。`timeout=0` 禁止超时清理，Ping 相关的不完整帧也会继续暂缓该 Ping 回复。
- `_dynamixel_remove_stuffing` 使用 `memchr` 找候选、`memcmp` 验证标记、`memmove` 一次压缩连续数据；校验必要填充字节，保留尾部短前缀和额外真实 FD，无填充时不搬移。
- Fast 段和固定读写/Ping 参数的 packed MEMORY VIEW 移入 `dynamixel.c`，CRC 尾部按 `DYNAMIXEL_FRAME_CRC_SIZE` 用小端 `memcpy` 读写；公共头文件只保留所需的前缀、帧和状态视图。接收仍直接借用 RX 存储，读回调直接写 TX 参数区。
- 保留公开 `struct dynamixel` 中旧状态字段与 `message_buffer` 的位置，作为实例布局兼容存储；这些字段不再参与运行。`struct dynamixel_write` 的首选字段为 `addr/length`，并保留 `address/len` union 别名供旧调用方迁移。
- baud 随配置复制，没有独立运行时 setter；切换波特率时由调用方调整 UART，并在实例静止时用新的独立配置重新初始化。
- Ping 时隙延迟使用有界乘加：默认配置走无除法的 32 位路径，只有自定义时序可能接近计时器上限时才进入饱和检查，避免大 guard/cap 组合回绕。
- 完整的 `{00, FF, FD}` 相关数据枚举、各切分位置、异常填充恢复及 65,540 字节请求压力用例仍在 `test_protocol.c` 中执行。

### 验证结果

| 检查 | 结果 |
|---|---|
| 主 SIL（assert=1） | **29/29 PASS**，包含两类各 1,000,000,000 轮的确定性压力 |
| 随机接收分块压力 | 1,000,000,000 轮；2,000,000,000 次随机分块接收调用，且每轮检查合法帧恢复 |
| 异常注入压力 | 1,000,000,000 次随机替换/插入；`injected=detected=1,000,000,000`，`missed=0`，每轮后续合法帧恢复 |
| Fast 独立回归（assert 0/1/2，UBSan trap） | **3/3 PASS** |
| 协议边界矩阵（assert 0/1/2 × 容量 11/256/65542，UBSan trap） | **9/9 PASS** |
| 公开头文件独立编译（3 头 × 3 断言 × 3 容量） | **27/27 PASS** |
| 固定版本 ROBOTIS Python/C++ SDK 联调 | **PASS**，覆盖六类 Sync/Bulk 指令；保留已知 Python SDK 填充缺陷说明 |
| ARM Cortex-M4 严格编译（C11、`-Wall -Wextra -Werror -Wpedantic`、O2、缓冲区 320） | **PASS**，对象 text 6,424 字节 |
| `git diff --check` | **PASS** |

Ping 低波特率时隙边界及 ID6@9600 的初始/重锚延迟由独立公式断言验证；这些新增低速时序属于软件模型，本轮未重新进行硬件测量。标准 SIL 使用 Qt MinGW GCC 13.1.0 和 Python 3.12/pyserial。已复核改动函数及回调契约的 `///` 文档覆盖；SIL、SDK 和目标编译结论仅适用于本节所述修订。

---

## 前次验证：合并写回调并完成 SIL

日期：2026-09-27（Asia/Shanghai）。写请求公共值结构 `struct dynamixel_write` 定义在 `dynamixel_define.h`，字段为 `reg`、`addr`、`length`、`data`；`on_write` 是普通 Write、组写和 Reg Write 的唯一回调。模块文档已按此接口更新。

完整入口 `SIL/build_and_test.ps1` 使用 Qt MinGW GCC 13.1.0 执行并全部通过：主 SIL **29/29**；两类确定性压力各 **500,000,000** 次，合计十亿输入；其中随机分块组产生十亿次随机接收调用（不含恢复帧），异常注入 `injected=detected=500,000,000`、`missed=0`；Fast UBSan 断言模式 0/1/2 **3/3**；协议边界 UBSan 断言模式 0/1/2 × 容量 11/256/65542 **9/9**；公开头独立编译 **27/27**；固定版本 ROBOTIS Python 和 C++ SDK 联调均通过，覆盖全部六类 Sync/Bulk 指令。

Python SDK 报告了固定上游版本的已知问题：Python `GroupSyncWrite` 对需要填充的数据生成缺少填充字节，组件按协议正确拒绝该帧；合法普通操作、无填充业务、原始错误和损坏后恢复通过，C++ SDK 单独验证了填充写入。此问题不影响 SIL 通过，也未修改 SDK 源码。

当前受支持产品调用方 `App/User/dynamixel_slave.c` 位于本组件可写根目录之外，尚未将该回调中的 `request->address` / `request->len` 更新为 `request->addr` / `request->length`，因此应用层目标编译尚未通过或执行。组件、SIL 和 SDK 桥已使用新字段完成验证。组件外文件写入的自动审批服务返回 503，未执行该写入；完成整机调用方验证仍需获批后更新应用字段并重新编译。

---

## 历史变更：删除消息缓冲区，去填充与普通读就地化

日期：2026-09-25（Asia/Shanghai）。本轮在"操作回调 + 内部数据流简化"的基线上继续，功能全部保留，目标是减少死代码、提高内存复用率、加速。改动为纯减法与就地化，不新增任何公开字段或配置项；公开 API 与回调契约不变。

整理前 `dynamixel.c` SHA256：`5547C05B301861E9A72E1125D89938426092343C285ECC02B1969D7A929781C4`。
整理后 `dynamixel.c` SHA256：`c8ed694bc7aafd5c24c9554d45d4e7d14c23b3299c9df3e64522033524d80c39`。

### 改动与收益

| 项 | 改动 | 收益 |
|---|---|---|
| 去填充就地化 | `_dynamixel_remove_stuffing` 直接写回 RX 内的 body；去填充只删 `FF FF FD FD` 的第四个 `FD`，写指针恒不越过读指针 | 去掉向 `message_buffer` 的 memcpy |
| 普通读就地化 | `_dynamixel_read` 让回调直接写入 TX 参数区（`sizeof(struct dynamixel_status_view)` 偏移），与 Fast 读一致 | 去掉普通读从消息区到 TX 的一次拷贝 |
| 应答就地填充 | `_dynamixel_status_reply` 检测 `params == &tx_buffer[write]` 时跳过 memcpy；有填充时从尾到头反向插入，写指针恒领先读指针 | 普通读零拷贝 |
| 删除 `message_buffer` | 从 `struct dynamixel` 移除第三个缓冲区及对齐断言 | 单实例 BSS **1836 → 1516 字节（-320 B，-17.4%）** |
| 删除死字段 | `_dynamixel_address_data` / `_dynamixel_access_data` / `_dynamixel_bulk_data` 的未引用 `bytes` 数组成员 | 减死代码（`ping_data.bytes` 仍被引用，保留） |

### 已执行验证（本轮全部运行，非仅编译）

MSYS2 编译器环境本轮不可用，SIL 改用 Qt 自带 MinGW GCC 13.1.0 编译并运行。ARM 目标侧用 `arm-none-eabi-gcc 14.3.1` 做严格编译与对象体积测量。

| 检查 | 结果 |
|---|---|
| 主 SIL（29 用例 + 十亿次压力，assert=1） | **29/29 PASS**，stress_random_chunks 5 亿输入 + stress_anomaly_injection injected=detected=5 亿、missed=0 |
| Fast 独立回归（assert 0/1/2，UBSan trap） | **3/3 PASS** |
| 协议矩阵（assert 0/1/2 × 容量 11/256/65542，UBSan trap） | **9/9 PASS** |
| 头文件独立编译（3 头 × 3 断言 × 3 容量） | **27/27 PASS** |
| ARM 严格编译（C11、-Wall -Wextra -Werror -Wpedantic、O2、Cortex-M4、320 容量） | **PASS** |
| 单实例 BSS（320 容量，ARM 目标） | **1516 字节**（基线 1836，省 320） |

反向就地填充的正确性：填充只在 `FF FF FD` 之后插入一个 `0xFD`，插入条件仅取决于当前字节及其前两个字节；尾到头的写法保证写游标 `dst >= src + 1`，即使 `params` 别名 TX 数据区，尚未读取的源字节也永不被覆盖。去填充同理，只删除字节故写游标不越过读游标。

### 公开契约边界

三个公开头文件：`dynamixel_config.h`、`dynamixel.h` 逐字不变；`dynamixel_define.h` 仅删除 `struct dynamixel` 的 `message_buffer` 成员，其余公开字段、顺序、对齐不变。实例布局因此缩小，但调用方（含 `App/User/dynamixel_slave.c` 的 `static struct dynamixel`）需整体重新编译——这是结构布局变更，不是源代码不兼容。公开 API 签名、回调签名、错误契约均不变。

---

## 前次变更：内部数据流与临时存储简化

日期：2026-09-25（Asia/Shanghai）。本轮在已经迁移操作回调的工作区上继续整理，仍为有状态单模块。用户要求先改代码、暂不运行 SIL；本节只记录源码审查和编译链接证据，动态行为、压力和硬件时序均为**未验证**。

整理前源码 SHA256：`0268A240C59E6AE5FCCC7A86845FB44805454729C07D6F224E01549410BDBBF8`。
整理后源码 SHA256：`5547C05B301861E9A72E1125D89938426092343C285ECC02B1969D7A929781C4`。

### 改动与公开契约边界

- 请求描述仅保留 ID、指令和原始参数，所有功能处理接收 const 请求；本机匹配结果保存在功能局部匿名结构中。删除无效成员赋值和改变 data/len 含义的写法；所有成员仍在提交状态和回调之前完整校验。
- 普通/Fast 组包函数接收 delay_us，不再按指令二次 switch。Ping、读、写和控制执行路径确定延迟，共享调度器和待发倒计时保持原实现。
- Bulk Read、Sync Write、Bulk Write 临时数组按 RX 容量限定，上限 253。320 字节配置分别最多暂存 62、153、51 个成员；11 字节等极小配置保留一个数组元素，避免零长数组。普通 Bulk Read 不再逐成员写入 Fast 长度表，聚合初始化仍明确赋值。
- Fast 读回调直接写入已检查容量的 TX 数据区，移除一次有效载荷 memcpy。成功和仅 Alert 保留全部数据，实际协议错误将完整固定宽度数据区清零；缺省、负值、非法状态及缺少发送回调仍按原规则结束本机链。
- Write/Reg Write 统一经过 `on_write(self, request)`；局部 `struct dynamixel_write` 用 `reg` 区分立即写入和登记，广播重锚删除由循环边界排除的条件，剩余时隙统一计算。
- 三个公开头文件与本轮基线逐字一致。五个公开入口函数体、CRC 函数/查表、收包解析、去填充、Fast 前驱接收/终止、调度和倒计时函数体逐字一致。回调仍接收组件所有、仅调用期间有效的字节存储，未增加对地址或对齐的要求。
- 不删除公开实例字段、不缩小公开数组、不移动公开 wire 类型。群组写仍保存原有公开成员元数据；本轮不改变布局和调用方签名。

### 已完成检查

| 检查 | 本轮证据 |
|---|---|
| 主机与 ARM 核心编译 | 两套编译器各 12/12：断言 0/1/2 × 缓冲区 11/256/320/65542；C11、-Wall -Wextra -Werror -Wpedantic、O2 |
| 公开头独立编译 | 每套编译器 36/36：三个头 × 上述 12 个配置，无兼容头强制注入 |
| SIL 编译链接 | 主入口 1、Fast 3、协议矩阵 12，共 16/16；Fast/协议矩阵带 UBSan trap 编译选项，未执行程序 |
| SDK 与 benchmark 链接 | 桥接 DLL 和 UCRT benchmark 各 1/1；未执行 SDK、benchmark 或 Sanitizer |
| 产品调用方 | 实际 App/User/dynamixel_slave.c 与组件按 AT32M412、320 缓冲区、默认 RDT=0 编译并完成可重定位链接；未进行完整固件链接 |
| 新增回归用例 | test_group_capacity 覆盖 Bulk Read、Fast Bulk Read、Sync Write、Bulk Write 的 1..253 成员，检查实际线上长度可容纳边界、末成员地址/数据、超长静默和对象守卫；仅编译，待运行 |
| 文档检查 | 24 个私有函数、5 个公开入口布局保持；私有函数 `///` brief 为简体中文、参数方向、返回契约及新增测试注释完整；公开定义不重复头注释。test_fast 的唯一权威注释仍在 test_main.c 的 extern 声明 |
| 复用与结构 | 全部私有函数存在生产调用；读/写各 3 个功能调用点，请求提交 9 个，组包 7 个。无新增函数或一行包装，仅保留一个指令 switch |
| 工作区检查 | git diff --check 通过；改动文件保持 CRLF；本轮临时对象和可执行文件清理，仅保留日志、源码基线和栈报告 |

### 静态资源对比

相同 ARM Cortex-M4 hard-float、O2 产品配置，arm-none-eabi-size 的对象 text 统计由 **6942 降到 6456 字节**，减少 486 字节；data/bss 均为零。该结果是组件目标文件体积，不是完整固件 Flash 占用或运行耗时测量。

为隔离 O2 内联差异，额外用两份源码相同的 `-O2 -fno-inline -fstack-usage` 配置检查函数自身栈帧：

| 函数 | 整理前 | 整理后 |
|---|---:|---:|
| Bulk Read | 872 字节 | 296 字节 |
| Sync Write | 344 字节 | 256 字节 |
| Bulk Write | 352 字节 | 160 字节 |

这些是关闭内联的编译器诊断，不含被调函数、库函数和应用回调，不是实际运行峰值。常规 O2 已将整理后的组处理内联到解析函数，因此不能直接用两个版本的单函数栈帧相减来声称产品峰值下降。

完整编译命令、退出码、公开头/函数基线比较和 .su 报告保存在本地临时目录。SIL、SDK、Sanitizer 执行、十亿次压力、实际性能和板级时序仍待验证；先前版本 PASS 不能证明本轮行为。

---

## 前次变更：操作回调与自动应答

日期：2026-09-25（Asia/Shanghai）。本轮由用户明确要求“删除 dynamixel_echo，改成 on_read/on_write”。组件保持有状态单模块架构。**公开配置、实例布局和应答契约已变更，全部调用方必须整体重新编译**。按用户安排不运行 SIL；当前结果只有静态检查、编译和链接，不是动态回归通过或合并许可。

### 接口差异与迁移

本轮继续合并写回调入口：删除公开 `config.on_reg_write`，`config.on_write` 改为接收 `const struct dynamixel_write *request`。结构体的 `addr`、`data`、`length` 与旧写回调含义相同，新增 `reg` 标记 Reg Write；所有配置初始化器、SIL 夹具和 IMU 应用必须整体重新编译。Reg Write/Action 协议行为保留，只改变同步回调的调用契约。

| 原契约 | 新契约和兼容影响 |
|---|---|
| `config.on_message(self, message)` | 删除，使用 `on_read(self, const struct dynamixel_read *)` 和 `on_write(self, const struct dynamixel_write *)`；地址已解码，读写数据均不带地址前缀 |
| `on_write(self, address, data, len)` + `on_reg_write(self, address, data, len)` | 合并为 `on_write(self, const struct dynamixel_write *request)`；`request->reg` 区分普通写和 Reg Write，数据字段为 `addr`/`data`/`length` |
| Reg Write 混在消息 switch 中 | 通过 `on_write(self, request)` 登记，`request->reg` 为 true；后续 `on_control(..., ACTION, ...)` 执行 |
| Action/Reboot/Reset/Clear/Backup | `on_control` 接收已校验长度的参数；应用决定选项及业务动作 |
| 手工 `dynamixel_echo`，可稍后提交 | 删除声明和实现，不保留包装；业务回调同步返回后自动构造并排程，取消异步补交 |
| 公开 `struct dynamixel_message` | 删除；请求描述符变为 .c 私有临时类型，应用接收解码参数并可读取 self 的请求元数据 |
| has_request/reply_allowed/reply_enable | 删除手工应答额度字段，pending 仅表示真实待发内容 |
| 应用指定读响应长度 | 成功或仅 Alert 填满请求长度；普通协议错误无数据，Fast 协议错误固定填零 |
| echo 返回本地 errno | 业务回调返回 0..255 的原始协议状态；负 errno 抑制应答，不映射为线上错误；大于 255 的非法结果丢弃 |

保留 init/create/delete/on_recv/on_step 五个公开函数和 on_send 签名。NULL 业务回调关闭对应操作；NULL on_send 关闭发送但不取消启用的业务。写广播和控制广播始终静默。配置只在实例静止时经独立 config 重新初始化，回调不能同实例重入或修改协议状态。

受影响调用方：SIL/test_main.c、test_protocol.c、test_fast.c、sdk_bridge.c、benchmark.c，以及实际 IMU 的 App/User/dynamixel_slave.c。SDK 桥导出接口不变，Python/C++ SDK 脚本无需改接口。应用候选文件保留 IMU 表、普通配置写入、传感器 Alert、组写/Reg Write 拒绝、控制指令拒绝及原波特率/ID/延迟生效顺序；发送通过签名正确的 UART 适配回调，移除原函数指针强转。

### 实现和静态检查

- 收包、CRC、去填充与结构校验之后，由一个指令 switch 选择功能处理。组请求检查所有成员和本机后的尾部，之后才提交状态和执行业务。
- 三种读取处理路径共用多步 `_dynamixel_read`；三种写入路径共用多步 `_dynamixel_write`。普通与 Fast 构造路径保留唯一 pending 计时；回调结束即复制到 TX 存储，不保留应用指针。
- 删除手工应答门控和仅供旧 echo 使用的私有资格/长度检查。Fast 回调缺省、返回负值/超范围或缺少发送回调时立即清理本机链；后续 FE 聚合仍按完整包长排空。
- 普通读原始响应超本机容量时，在业务回调前回应 DATA_LIMIT；填充后溢出则发无数据 DATA_LIMIT。Fast 本机段与聚合容量继续在功能校验阶段检查。
- 24 个私有函数全部位于 5 个公开定义之前，均有真实生产调用；核心新增函数表达完整行为，不新增内部头文件、setter 或分发表。CRC 更新函数、零初值宏和 256 项表保持不变。
- 检查核心私有函数、公开声明、迁移后的业务回调和测试函数的 `///` brief（简体中文）、参数方向与非 void 返回说明；公开实现在头文件注释之外不重复文档。test_fast 的权威注释在 test_main.c 的首个声明。回调注释包含可选性、同步时机、指针寿命及禁止重入。
- 本轮改动未新增空实现、注释掉的旧代码或凑行数包装。应用同步后 rg 检查组件 C/H/C++ 和 IMU 调用方，无 dynamixel_echo、on_message、struct dynamixel_message、has_request、reply_allowed、reply_enable 残留；git diff --check 通过。

### 已执行编译和链接

主机：`gcc.exe (x86_64-posix-seh-rev1, Built by MinGW-Builds project) 13.1.0`。目标：`arm-none-eabi-gcc.exe (Arm GNU Toolchain 14.3.Rel1 (Build arm-14.174)) 14.3.1 20250623`。核心使用 `-std=c11 -Wall -Wextra -Werror -Wpedantic -O2`，ARM 为 Cortex-M4 hard-float。应用保留 `-Wall -Wextra -Werror`，既有平台头使用扩展，未追加 Wpedantic。

| 检查 | 当前结果及边界 |
|---|---|
| 核心主机 / ARM | 各 3 断言模式 × 11/256/65542 容量，分别 9/9 通过 |
| 头文件独立编译 | 各 3 头文件 × 3 断言 × 3 容量，主机 27/27、ARM 27/27；不注入 compat.h |
| SIL 构建 | 主测试含 Fast 1 个、Fast 独立 3 个、协议边界 9 个，13/13 编译链接通过；独立测试带 UBSan trap，但未执行 |
| SDK 桥 | DLL 编译链接通过，未加载 DLL 或运行 SDK 联调 |
| 性能夹具 | `-D_UCRT -lucrt` 编译链接通过，未运行；此 MinGW 默认 CRT 缺少既有 timespec_get，显式使用 UCRT，未更改计时实现 |
| 产品配置 | AT32M412CBT7、容量 320、默认 RDT 0 的核心和应用候选编译通过，二者可重定位链接通过 |
| 检查夹具修正 | 纯宏配置头在 Wpedantic 下形成空翻译单元，检查输入追加 _Static_assert 后通过；未往生产头加入占位声明 |

可重定位链接只用于核对组件和应用之间的符号，不是整机固件链接。构建产物仅位于临时目录。核心 SHA256：`0268A240C59E6AE5FCCC7A86845FB44805454729C07D6F224E01549410BDBBF8`。应用候选 SHA256：`7B1FCAD6E5896CFBFE592B9E048F62555EB825149C3E7DE251FFADBD82097E54`。

### 已迁移测试和待执行验证

| 路径 | 已准备的回归源码；本轮未运行 |
|---|---|
| 普通业务 | 解码地址/纯数据；Read/Write/Reg Write/Action 分别回调；一次应答；NULL、负 errno、超 255；0..255 状态和 Alert 保真 |
| 容量 | 真实 Read 遍历 uint16 长度域；原始/填充后边界；回调前容量检查；超限后恢复 |
| 广播和拒绝 | 广播写/控制静默；无本机不回调；完整尾部校验；拒绝不破坏旧 pending；后续合法帧恢复 |
| Fast | 既有官方向量、分片、前驱 CRC/ID、固定错误零填充、Alert 数据、后继原始载荷内嵌合法 Ping、关闭/拒绝回调后的清理恢复 |
| 计时和隔离 | RDT、广播空闲门/重锚、零 step、粗细步进、Fast 首段/后继、超时、多实例、重新初始化 |
| 压力 | 两个 uint64 循环各 500000000 次，保留十亿输入和步进要求，未减少次数或以短版代替 |

SIL、SDK、Sanitizer 运行、十亿次压力、性能、整机编译链接和硬件时序仍为**未验证**；后续必须执行完整入口和产品检查才能给出运行结论。历史 PASS 不适用于本轮源码。

应用写回状态：已获授权并更新 App/User/dynamixel_slave.c；写入前检查原文件哈希与审查基线一致，写入后哈希与编译候选一致。已对写回后的实际路径再次完成 ARM 产品配置编译，无告警或错误。

---

以下均为历史记录；“保持接口不变”“六个入口”“echo”及 PASS 指对应旧版本。

## 历史记录：按功能分发与统一回复计时的架构整理

本次以整理前的当前工作区为基线，保持有状态单模块结构。公开 API、公开配置、结构布局、回调签名及生命周期约定均未变更；三个公开头文件逐字比较一致。按用户要求暂不运行 SIL，以下结论只覆盖静态检查和编译。

源码 SHA256：`7EF81135490B0CBD8A37DEB9854D68A507D1FF28CD3CE3D34106AD080A47346E`。

### 实现变化

- 接收组帧、CRC、去填充后，由一个 switch 分到 Ping、Read、Write、Sync Read、Bulk Read、Sync Write、Bulk Write 和固定长度控制指令。普通读写不再经过混合成员解析。
- 每个功能完成全部参数校验后，才调用共享的请求提交逻辑；找到本机组成员后仍继续检查整个尾部。保留拒绝时不取消旧 pending、不调用业务回调的边界。
- 普通回复和 Fast 片段共用一个设置 pending 的入口、一份待发倒计时。普通回复按指令选择延迟，Fast 只给首成员装载 RDT；前驱接收不再重复设置延迟。
- 所有私有实现都位于公开 API 之前，不保留前置声明。CRC 表移为文件级 static const，256 项与基线逐项一致；累计 CRC 函数与零初值宏保留。
- 固定读写参数以私有 packed union 描述，并检查尺寸和关键偏移；未删除既有公开类型或字段，也未增加内部头文件或通用函数指针分发表。
- 四处成员去重位图索引统一使用 `id >> 3U` 和 `id & 7U`，分别等价于原来的 `/ 8U` 和 `% 8U`；操作数均为 `uint8_t`。此次只改本地位图位置计算，位图访问仍使用 `U8_GET_FIELD` / `U8_SET_FIELD`。改后重新通过下列 ARM 和主机各 9 组编译检查，函数文档及公开接口未变，仍未运行 SIL。
- 继续检查生产源码和公开头文件中的乘除、取模：初始化的无符号 `/ 2U` 改为 `>> 1U`，Fast Bulk 的 `uint16_t` 数组复制字节数改为 `(size_t)group.count << 1U`。保留仅在初始化执行的可变波特率除法、非二次幂乘法及编译期常量表达式；没有新增替代除法的封装、查表或浮点近似。

### 已执行检查

| 检查 | 证据与结果 |
|---|---|
| ARM 严格编译 | Cortex-M4，C11、-Wall -Wextra -Werror -Wpedantic、O2，3 种断言模式 × 11/256/65542 容量共 9 组 PASS；临时对象清理完毕 |
| 主机严格语法检查 | MinGW GCC 13.1，相同 3×3 配置及告警选项，9 组 PASS |
| 算术改写后的编译与汇编 | 最终源码重新通过上述两套 3×3 编译矩阵；最后两处移位改写前后的 Cortex-M4/-O2 汇编逐字一致，SHA256 均为 814EF6040D9480C8A5CB1D95698DDC12B1DBF04E343A034B0B04BF8C6D531515。比较配置为断言模式 1、容量 256；唯一除法指令为 dynamixel_init 中的 udiv。编译器已完成这些等价优化，不能据此声称额外提速 |
| 公开合同差异 | dynamixel.h、dynamixel_define.h、dynamixel_config.h 与本轮基线逐字一致；公开函数体仅 echo 中的私有被调函数重命名，以及 init 中等价的无符号除 2 改为右移 1 位 |
| 保留的接收与恢复逻辑 | 组帧分析、前缀移除、去填充及 Fast abort 函数体与基线逐字一致；Fast 等待前驱、后继排空和超时仍保留 |
| 函数布局和引用 | 23 个私有函数全部在 6 个公开函数之前；全部私有函数有生产调用，无旧混合解析和已移除辅助函数的源码引用 |
| 文档和简短函数 | 全部私有函数具有紧邻定义的简体中文 `///` brief、完整参数方向与非 void 返回说明；公开注释仍唯一保留在头文件，未新增空块或单表达式包装 |
| 复用边界 | 请求提交被各功能和未知指令使用；业务交付由 7 个功能路径使用；Fast 初始化供两种组读使用且包含完整状态转换；回复排程供普通与 Fast 两种构造路径使用 |
| 空白检查 | git diff --check PASS，源码保留 CRLF |

新结构将原来一个带多个模式开关的解析器分成按指令阅读的处理函数。总函数数从 21 增至 29，新增函数对应完整功能或共享状态转换，不以减少函数数量作为本次可读性目标。普通路径不再声明组列表暂存；本次未测性能和目标栈占用，不将源码变化表述成性能提升。

### 待执行验证

本轮未执行 SIL、官方 SDK 联调、UBSan/ASan、十亿次压力、完整应用链接或板级时序验证。编译通过不等于行为回归通过，本轮状态为“代码整理完成，动态验证待执行”。后续应从现有 SIL 入口验证各功能、畸形组尾部后恢复、旧 pending 保留、延迟 echo、普通广播重锚、Fast 前驱和超时，压力计数仍按原要求完整执行。

以下 PASS、性能和 SDK 记录属于历史版本，不能用作本轮架构整理的验证结果。

日期：2026-09-15，2026-09-21 增量复核。范围为 Protocol 2.0 从站组件、SIL、实际官方 SDK 联调及协议性能优化。旧报告的 27/28 结果属于修复前版本；无成员 Sync Read 的错误测试预期已经纠正，不能作为当前实现结论。

## 历史记录：2026-09-15 验证状态

此前完整入口 **PASS，退出码 0，主测试 29/29**；独立矩阵、实际官方 SDK 和十亿次输入压力全部通过，总用时约 213 秒。11 个生产、头文件、测试和脚本的运行前后 SHA256 一致。生产源码 SHA256：`BC658E152CC6259F4B967CA130DEA1A533E7329D98D3D799971FE68911D8C720`，该哈希和结论对应 2026-09-15 基线版本。

日志保存在本地临时目录。随机输入 seed=3608174317，共 500000000 次；异常输入 seed=1592645392，共 500000000 次，injected=detected=500000000、missed=0。每次均检查守卫和随后合法帧恢复。中间版本的通过结果不计入本次最终十亿次统计。

## 完成的修复

| 范围 | 结果和独立证据 |
|---|---|
| echo 长度安全 | 32 位预检原始/填充后总长，限制 16 位线上 Length；穷举全部 65536 个 uint16 长度，验证失败不改 TX、不丢额度 |
| 容量边界 | 11、256、65542 三容量；最大 RX、原始与填充后 TX 的精确边界；无 65536 回绕 |
| Sync/Bulk 普通读写 | FE 广播约束、非空唯一合法 ID、非零长度、地址范围、完整尾部校验；无本机不交付 |
| 校验先于副作用 | 本机写片段截断、后续成员截断、重复/非法 ID、畸形 Bulk 尾部均不回调、不覆盖旧应答 |
| 普通字节填充 | 从 Instruction 起处理，缺失填充拒绝；真实 SDK 填充数据互通 |
| 时间 | elapsed=0 无副作用；粗/细步进的空闲门和接收超时等价；超时重扫产生的新应答不扣旧时间 |
| 普通广播 | ID0 独立时隙；按成员序号；前序状态 CRC 检查，重复/旧状态不倒退进度 |
| Fast Read | 真正无填充聚合状态、逐段累计 CRC、成员关联、首段和追加段、首段执行 RDT、后继段仅等前驱校验和有限超时 |
| Fast 原始载荷隔离 | 已完成设备、非成员及坏链按包长排空；原始载荷中嵌入合法普通指令不会执行 |
| 配置 | NONE 模式仍检查 ID/baud 范围；初始化不读取旧实例，三断言配置编译验证 |

普通组成员验证采用单遍和 32 字节位图。Fast 聚合可超过本机缓冲区，逐段累计 CRC，不缓存整个应答。原始包不需要填充时同步借用 RX 数据；连续包最终只搬移一次残片。

## 官方 SDK 实际联调

固定官方提交：`e1252983b43d87ed56cb25e38a12c835e53cd933`。SDK 源文件不修改，下载到临时缓存；主站实际运行官方类，不使用测试自行重写的主站编码器或解析器。

| 官方实现 | 实际交互 |
|---|---|
| Python GroupSyncRead / GroupSyncWrite | 公共地址和长度，三个设备按 3,7,4 顺序，读写实际测试控制表 |
| Python GroupBulkRead / GroupBulkWrite | 每设备独立地址及不同数据长度 |
| C++ GroupSyncWrite / GroupBulkWrite | 发送必须填充的 FF FF FD 数据，验证三个组件实例的实际写入 |
| C++ GroupFastSyncRead / GroupFastBulkRead | 合并包、404 字节聚合、原始 FF FF FD、累计 CRC 和异构长度 |

分块大小为 1、2、7、256；总线向所有非发送节点递交实际发出的字节。覆盖原始错误 0x84、固定宽度错误数据、重复成员拒绝、CRC 错误后恢复。用官方 C++ SDK 构造完整 Write 请求并嵌入 Fast 原始数据，确认已完成成员和非成员均不执行；聚合结束后紧接正常 Write 可以执行。

**确定的上游限制：**该固定版本 Python `txPacket()` 忽略 `addStuffing()` 返回的新列表，需要填充的写包实际没有填充。测试明确复现该缺陷及组件拒绝结果；同场景由未经修改的官方 C++ SDK 完成合法写入验证。不将上游非法输出当成组件应接受的兼容格式。Python 普通读取解析组件填充应答正常。

复现命令：

```powershell
python Components/dynamixel/SIL/test_sdk.py
```

首次运行需要网络下载固定 SDK，Python 需要 pyserial 以导入官方包；无需串口硬件。C 桥模拟控制表和传输时间，不是硬件电气联调。

## 编译与运行矩阵

| 检查 | 配置和结果 |
|---|---|
| 独立头文件 | 3 个公开头 × 3 断言 × 3 容量，共 27 个严格 C11 编译通过，不依赖 compat.h |
| 独立边界 | 3 断言 × 11/256/65542，UBSan trap；各容量分别 3/10/11 组，共 72 组通过 |
| Fast 独立回归 | 默认容量 × 3 断言，UBSan trap；官方黄金向量、所有请求切分、响应分块、错误和超时 |
| ARM | Cortex-M4，严格 C11 -Wall -Wextra -Werror，3 断言 × 3 容量编译通过 |
| 实际 HPM6E80 工具链 | SEGGER GCC 14.3.0 + assembler，rv32imac_zicsr_zifencei_zba_zbb_zbc_zbs/ilp32/O3，3×3 编译和汇编通过 |
| 应用工程 | SEGGER Embedded Studio 8.30，App Release 编译链接成功，dynamixel.o、调用方对象及 App.elf 时间戳晚于改动 |
| Sanitizer 限制 | 使用 UBSan trap；本机未提供可用 ASan 库，不声称 ASan 通过 |

主机编译器为 MSYS2 UCRT GCC/G++ 16.1.0。完整入口：

```powershell
& ./Components/dynamixel/SIL/build_and_test.ps1
```

压力是 5 亿随机输入加 5 亿合法基线的随机替换/插入，合计十亿；每输入检查守卫、清理和随后合法帧恢复，异常须 injected=detected、missed=0。随机输入分两块传入，两个活动合计至少十亿次包含 0..UINT32_MAX 的 step 调用。它不是穷举所有随机报文组合；固定域长度和切分点另由独立边界用例覆盖。

## 性能

以“主要长度、成员和计时修复后，无复制和批量搬移优化之前”的源码为基线，不以有越界缺陷的旧实现作为性能目标。当前版本还包含更完整的 Fast 原始载荷隔离。基线 SHA256 为 `E4308FD6CD72C47A20E87A27DCA57B836E62408727562268A154586C28B097AE`，留存在临时目录。

Ryzen 9 8945HX、GCC16.1、O3、默认 256 缓冲，三组交替执行取中位数；普通操作各 200 万次，Fast 为 200 万次完整三节点链。输出校验和一致：2561032704；2200 万消息、1000 万发送，API 错误为 0。

| 用例 | 基线 ns/操作 | 当前 ns/操作 | 解读 |
|---|---:|---:|---|
| 单播 Read 接收 | 28.3 | 21.6 | 耗时下降 23.7% |
| 连续 8 包，每包 | 22.7 | 18.1 | 耗时下降 20.3% |
| 外国 Read 跳过 | 7.4 | 6.9 | 保留快速路径 |
| 8 成员 Sync Read | 55.8 | 53.7 | 变化较小 |
| 8 成员 Bulk Read | 112.3 | 113.6 | 变化较小 |
| 8 成员 Sync Write | 120.8 | 119.5 | 变化较小 |
| 8 成员 Bulk Write | 179.9 | 183.8 | 变化较小 |
| 240 字节普通 echo | 625.3 | 628.3 | 基本持平 |
| 180 字节需填充 echo | 679.6 | 684.6 | 基本持平 |
| 三节点 Fast 链 | 289.8 | 282.4 | 小幅变化，不作为主要提速结论 |

这是主机合成处理基准，不含串口传输、USB、RTOS 或收发器开销，不能当作 MCU 上的 ns 数值或物理带宽。约 4% 以内的变化受系统负载和布局影响，不逐项宣称可靠改善。

`SIL/benchmark.c` 保留可复现夹具。配置除法只在 init 中一次完成：从两字节时间向上取整结果推导单字节预算。实际 RISC-V 汇编仅在 init 及 create 内联初始化中各有一个 divu，recv/echo/step 无除法、余数和 64 位除法辅助调用。

从项目根目录运行当前性能夹具：

```powershell
$env:PATH = 'C:/msys64/ucrt64/bin;' + $env:PATH
& C:/msys64/ucrt64/bin/gcc.exe -std=c11 -Wall -Wextra -Werror -O3 -IComponents/base -IComponents/dynamixel Components/dynamixel/SIL/benchmark.c Components/dynamixel/dynamixel.c -o Components/dynamixel/SIL/benchmark.exe
& ./Components/dynamixel/SIL/benchmark.exe
```

## 契约、迁移和残余范围

函数签名和配置字段语义保持不变；实例结构新增字段，index/pending_length 变为 32 位，调用方必须整体重新编译。非法组请求不再回调，Fast on_send 可能传入追加片段；具体迁移已在 dynamixel.md 和头文件说明。

公开 API 权威注释保持在头文件，私有函数具有简体中文 brief/param/return；新增参数带方向和借用寿命。文档采用中文，已清理旧的“单播 Ping 立即回复”“Fast 无地址”“组读按数字 ID”等失效描述。原有 Ping 硬件测量来源保留但不作为本轮硬件结果。

## 2026-09-21 增量修复复核

针对 `0x8A` Fast Sync Read 和 `0x9A` Fast Bulk Read，修复后只有成员序号 0 的聚合首段装载 `broadcast_base_us`；后继成员在前驱段校验完成后将 `pending_us` 保持为 0，不再追加本机 RDT。该行为不改变前驱校验、累计 CRC、超时清理或普通 Sync/Bulk 调度。

回归夹具将 RDT 固定为 500 us，并明确断言首段为 500 us、后继段为 0 us；Clang C11 `-Wall -Wextra -Werror` + UBSan trap 的 `DYNAMIXEL_ASSERT_MODE=0/1/2` 三种 Fast 独立回归均 **PASS**。默认协议组件的 `65542` 字节容量边界回归也 **PASS**。测试中用于触发零等待发送的 1 us 是 `on_step()` 的最小正时间步，不是后继段的 RDT。本增量未重新宣称上一节的完整 SDK 和十亿次压力结论。

本次未烧录或连接真实舵机，不证明 USB 枚举、电气方向切换、各型号实际控制表、混合真机 RDT 或 253 设备总线时序。默认 256 缓冲也不容纳完整 253 ID 的 Sync 请求。应用当前仍返回 Instruction Error 且未启用 Dynamixel 入口，业务控制表和启用动作不属于本轮协议层实现。

## 2026-10-08 增量 API 调整：on_read 请求描述符

按用户要求，公开回调从 `error_t (*on_read)(dynamixel_t self, uint16_t address, void *data, uint16_t len)` 改为 `error_t (*on_read)(dynamixel_t self, const struct dynamixel_read *request)`。新增公开值类型包含 `address`（CPU 字节序）、`data`（组件拥有且回调可写的输出存储）和 `len`（精确读取长度）；描述符与缓冲区仍仅在同步回调期间有效，回调状态语义不变。

这是源代码与回调调用 ABI 不兼容变更。所有使用 `struct dynamixel_config.on_read` 的调用方必须将旧参数改为 `request->address`、`request->data`、`request->len` 并整体重新编译。仓库内同步更新了组件读处理、SIL 普通/协议/Fast 回调、SDK 桥、性能夹具及 `dynamixel.md`；当前仓库搜索未发现其余 DYNAMIXEL 回调定义或配置赋值点。

静态检查：`git diff --check` 通过；源代码回调实现和配置赋值点已检索，未发现旧函数签名残留。动态验证尚未执行：`SIL/build_and_test.ps1` 因当前环境找不到 GCC 或 Clang 而退出，已检查脚本列出的 MSYS2 GCC/Clang 路径也不存在。因此本次不声称编译或 SIL 回归通过。
