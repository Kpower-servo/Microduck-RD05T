# Modbus 组件说明

## 模块概述

`modbus` 是一个平台无关的 Modbus 协议族组件，提供公共从站节点管理、Modbus RTU 主站与从站、Modbus TCP 主站与从站，以及 RTU CRC 和 TCP 字节流重组能力。组件只负责协议帧构造、校验、状态推进、请求关联和同步业务回调，不直接操作 UART、RS-485 收发使能、DMA、socket、线程、定时器或系统时钟。

模块采用实例化设计。每个主站、从站和 TCP 连接使用独立对象，所有可变状态均保存在对象内部；不同实例之间没有共享的可变协议状态。应用既可以提供静态对象存储并调用 `init`，也可以通过对应的 `create/delete` 接口使用动态对象。

当前明确支持 FC01、FC02、FC03、FC04、FC05、FC06、FC0F、FC10 和 FC17。该范围不代表完整实现全部 Modbus 功能，也不等同于通过 Modbus 协议认证。

## 验证状态

统一门禁入口为 `SIL/build_and_test.ps1`。当前代码已经完成以下软件验证：

- 主机常规 SIL：8 个套件，合计 `98/98 PASS`。
- ASan/UBSan：RTU、TCP 和生命周期套件合计 `66/66 PASS`。
- RTU 确定性随机字节流压力：`1,000,000,000 PASS`，`missed=0`。
- TCP 确定性随机字节流压力：`1,000,000,000 PASS`，`missed=0`。
- Arm Cortex-M4 严格编译和最终链接：`PASS`，链接启用 `--fatal-warnings`。

物理板级运行和物理真实大端处理器运行仍为 `Unverified`。模拟大端条件编译、主机运行和 Arm 链接不能替代这两项硬件证据。编译器版本、seed、计数和完整门禁结果见 `SIL_REPORT.md`。

## 架构与文件职责

| 子模块 | 公共入口 | 职责 |
|---|---|---|
| 配置与公共定义 | `modbus_config.h`、`modbus_define.h` | 断言模式、缓冲容量、功能码、异常码、请求描述符和公共对象定义 |
| 公共节点层 | `modbus.h`、`modbus.c` | 从站节点注册、所有权、异常码与 `errno.h` 映射、线圈填充位校验 |
| RTU 公共层 | `modbus_rtu.h`、`modbus_rtu.c` | RTU packed 线格式、帧缓冲和 CRC16 |
| RTU 主站 | `modbus_rtu_master.h`、`modbus_rtu_master.c` | 请求构造、响应校验、帧间隔和事务超时 |
| RTU 从站 | `modbus_rtu_slave.h`、`modbus_rtu_slave.c` | 帧间隔定界、节点分发、业务执行和响应构造 |
| TCP 公共层 | `modbus_tcp.h`、`modbus_tcp.c` | MBAP 构造、ADU 发送和 TCP 字节流重组 |
| TCP 主站 | `modbus_tcp_master.h`、`modbus_tcp_master.c` | Transaction ID 分配、请求关联、超时和致命流错误处理 |
| TCP 从站 | `modbus_tcp_slave.h`、`modbus_tcp_slave.c` | 每连接字节流解析、Unit ID 分发、业务执行和响应构造 |

`modbus.h` 是高层聚合头，会包含 RTU/TCP 主从站接口。只使用某个公共层时，也可以直接包含对应的独立公共头。

## 子模块文档导航

顶层 `modbus.md`（即本模块的 `MODBUS.md` 综合说明）只描述组件边界、公共契约、移植方式和跨传输限制。每个协议子模块的头文件、公开结构、函数参数、返回值、调用时序和专属限制见下列文档：

| 子模块 | 详细接口文档 |
|---|---|
| 公共节点层（`modbus.c/.h`） | [`modbus_node.md`](modbus_node.md)；本文保留跨传输回调契约 |
| RTU 公共线格式与 CRC（`modbus_rtu.c/.h`） | [`modbus_rtu.md`](modbus_rtu.md) |
| RTU 主站（`modbus_rtu_master.c/.h`） | [`modbus_rtu_master.md`](modbus_rtu_master.md) |
| RTU 从站（`modbus_rtu_slave.c/.h`） | [`modbus_rtu_slave.md`](modbus_rtu_slave.md) |
| TCP 公共 MBAP 与字节流（`modbus_tcp.c/.h`） | [`modbus_tcp.md`](modbus_tcp.md) |
| TCP 主站（`modbus_tcp_master.c/.h`） | [`modbus_tcp_master.md`](modbus_tcp_master.md) |
| TCP 从站（`modbus_tcp_slave.c/.h`） | [`modbus_tcp_slave.md`](modbus_tcp_slave.md) |

## 支持的功能码

| 功能码 | `modbus_cmd_t` | 主站 `data` 方向 | 数量限制 |
|---|---|---|---|
| FC01 读线圈 | `MODBUS_READ_COIL` | 输出 | `1..2000` |
| FC02 读离散输入 | `MODBUS_READ_INPUT_COIL` | 输出 | `1..2000` |
| FC03 读保持寄存器 | `MODBUS_READ_REGS` | 输出 | `1..125` |
| FC04 读输入寄存器 | `MODBUS_READ_INPUT_REGS` | 输出 | `1..125` |
| FC05 写单线圈 | `MODBUS_WRITE_SINGLE_COIL` | 输入，`len` 必须为 1 | 1 |
| FC06 写单寄存器 | `MODBUS_WRITE_SINGLE_REG` | 输入，`len` 必须为 1 | 1 |
| FC0F 写多线圈 | `MODBUS_WRITE_MUL_COILS` | 输入 | `1..1968` |
| FC10 写多寄存器 | `MODBUS_WRITE_MUL_REGS` | 输入 | `1..123` |
| FC17 读写多寄存器 | `MODBUS_READ_WRITE_REGS` | 使用独立读写字段 | 读 `1..125`，写 `1..121` |

线圈在应用侧仍使用 `uint16_t` 元素数组，每个非零值编码为 ON，读取结果写成 `0` 或 `1`。所有地址都必须满足“起始地址 + 数量不超过 `0x10000`”。主站对未支持命令返回 `EINVAL`；从站对包络合法的未知单播功能码返回异常 `01`。

## 移植指南

### 工具链与平台依赖

- 生产代码以 C11 编译，建议至少启用 `-std=c11 -Wall -Wextra -Werror`。
- 组件依赖同仓库 `base.h` 的端序和位字段宏。典型 include 路径为 `Components/base` 和 `Components/modbus`。
- 组件只使用 `stdint.h`、`stdbool.h`、`errno.h`、`stddef.h`、`stdlib.h` 和 `string.h` 等标准头，不依赖 CMSIS、芯片 SDK、RTOS 或编译器内建临界区。
- 静态对象路径不使用堆；`create/delete` 路径要求目标 C 库提供可用的 `malloc/free`。
- UART、RS-485 DE/RE、TCP socket、连接建立与关闭、任务调度、超时 tick 和同实例互斥全部由应用提供。

### 源文件集成

最简单且与统一 SIL 构建一致的方式是编译全部 7 个生产源：

```text
modbus.c
modbus_rtu.c
modbus_rtu_master.c
modbus_rtu_slave.c
modbus_tcp.c
modbus_tcp_master.c
modbus_tcp_slave.c
```

需要裁剪时，可按下表选择最小生产源集合：

| 使用能力 | 必需生产源 |
|---|---|
| 公共节点层 | `modbus.c` |
| 仅 RTU CRC | `modbus_rtu.c` |
| RTU 主站 | `modbus.c`、`modbus_rtu.c`、`modbus_rtu_master.c` |
| RTU 从站 | `modbus.c`、`modbus_rtu.c`、`modbus_rtu_slave.c` |
| 仅 TCP MBAP 发送/字节流重组 | `modbus_tcp.c` |
| TCP 主站 | `modbus.c`、`modbus_tcp.c`、`modbus_tcp_master.c` |
| TCP 从站 | `modbus.c`、`modbus_tcp.c`、`modbus_tcp_slave.c` |

`SIL/compat.h` 只属于测试环境，产品代码和公共头不得依赖它。

### 编译配置

`modbus_config.h` 提供以下调用方配置：

| 宏 | 默认值 | 合法范围或含义 |
|---|---:|---|
| `MODBUS_ASSERT_MODE` | `MODBUS_ASSERT_MODE_RETURN` | `NONE`、`RETURN` 或 `LOOP` |
| `MODBUS_RTU_BUFFER_SIZE` | 264 | `8..65535` 字节 |
| `MODBUS_TCP_BUFFER_SIZE` | 260 | `12..260` 字节 |

`RETURN` 在必填参数断言失败时返回指定的 `errno.h` 错误；`LOOP` 进入不可返回循环；`NONE` 移除这些断言，调用方必须完全满足公共 API 前置条件。所有包含公共对象定义或编译生产源的 translation unit 必须使用相同宏值，否则对象布局或断言行为不一致。

默认缓冲可覆盖已声明功能的标准最大帧。减小缓冲会减少对象占用，但即使数量没有超过协议上限，只要最大请求或响应装不下，主站也会在发送前返回 `EINVAL`。`MODBUS_TCP_BUFFER_SIZE=260` 才能容纳最大 260 字节标准 ADU。

### 传输与计时适配

`on_send(data, len)` 是同步回调。应用必须在回调返回前把帧复制到传输层自有缓冲，或完成不再借用该指针的同步发送；不能让异步 DMA 或驱动在回调返回后继续读取 `data`。回调返回类型是 `void`，组件无法从该回调直接获得 UART 或 socket 发送失败；传输错误、关闭连接和必要的协议对象停止由应用处理。

RTU 从站的 `interval` 与 `modbus_rtu_slave_on_step` 的 `elapsed_us` 均以微秒（µs）为单位，`elapsed_us` 表示自上次调用以来经过的微秒数。`interval` 应根据当前波特率、数据位、校验位和停止位换算为符合 Modbus Serial Line 规范的帧间静默时间；组件不会读取串口参数或自行计算字符时间。主站的 `interval` 与请求 `timeout` 同样以微秒为单位，与传给 `on_step` 的 `elapsed_us` 一致。

TCP 不使用时间间隔识别帧边界，MBAP `Length` 决定 ADU 长度。`struct modbus_tcp_master_config.interval` 仅为源兼容保留，初始化时应设为 0；TCP 主站仍需要周期调用 `modbus_tcp_master_on_step` 才能执行非零请求超时。

## 对象与数据生命周期

静态对象由调用方声明为 `struct modbus_rtu_master`、`struct modbus_rtu_slave`、`struct modbus_tcp_master` 或 `struct modbus_tcp_slave`，再把地址传给 `init`。`self` 可以包含任意未初始化字节；初始化会校验独立的外部配置，然后清空整个对象并按值复制配置。

`config` 不得位于 `self` 内部。配置对象本身只需在 `init` 调用期间有效，但其中指向的回调代码和回调依赖的外部资源必须在实例使用期间持续有效。重初始化只能在对象静止且没有同步回调、并发 API 或 DMA 写入时执行。

从站重复初始化前必须先调用 `stop`，以释放动态节点并解除静态节点所有权。直接覆盖一个仍持有子节点的从站会泄漏动态节点，并使静态节点保留失效的 owner 关系。

动态路径的 `create` 分配一个主对象并复用对应 `init`；初始化失败时释放对象并返回 `NULL`。`delete` 只接受匹配 `create` 返回的对象，成功后将调用方句柄置为 `NULL`。禁止把栈对象、静态对象、外部对象或已释放对象传给 `delete`。

## 主站请求描述符

普通功能码使用 `struct modbus_execute` 的以下字段：

- `id`：RTU Slave ID 或 TCP Unit ID。
- `cmd`：功能码枚举。
- `timeout`：事务超时；0 表示禁用事务超时。
- `addr`、`len`、`data`：起始地址、元素数量和数据数组。

例如读取两个保持寄存器：

```c
uint16_t registers[2] = {0};
struct modbus_execute request = {
    .id = 1U,
    .cmd = MODBUS_READ_REGS,
    .timeout = 1000U,
    .addr = 0U,
    .len = 2U,
    .data = registers,
};

error_t error = modbus_rtu_master_execution(&master, &request);
```

FC17 使用独立的 `read_addr/read_len/read_data` 和 `write_addr/write_len/write_data`：

```c
uint16_t read_data[2] = {0};
uint16_t write_data[2] = {0x1234U, 0x5678U};
struct modbus_execute request = {
    .id = 1U,
    .cmd = MODBUS_READ_WRITE_REGS,
    .timeout = 1000U,
    .read_addr = 0U,
    .read_len = 2U,
    .read_data = read_data,
    .write_addr = 10U,
    .write_len = 2U,
    .write_data = write_data,
};
```

执行函数会按值复制描述符，因此描述符本身在调用返回后可以失效。描述符中的数据指针仍是借用指针，必须保持有效直到成功、异常、超时或其他终态的 `on_completion` 返回。写数据在此期间不得修改；读数据只有在完整响应通过校验后才提交。

## 公共节点子模块

从站通过 `struct modbus_slave` 把 Unit ID 或 Slave ID 映射到同步 `on_read/on_write` 业务回调。RTU/TCP 从站初始化时已经建立内部 root 节点，常规应用不需要单独管理 `struct modbus_slave_root`。

静态节点的调用顺序如下：

1. 声明在整个注册期内有效的 `struct modbus_slave`。
2. 调用 `modbus_slave_node_init(&node, id, on_read, on_write)`。
3. 调用 `modbus_rtu_slave_add_node` 或 `modbus_tcp_slave_add_node`。
4. 复用或销毁静态节点前，调用对应的 `remove_node`；该操作只解除链接，不释放内存。

动态节点直接使用对应从站的 `create_node` 创建并注册，使用 `delete_node` 删除。相同 ID 已对应 root 或动态节点时，`create_node` 更新该节点的回调并返回原节点；相同 ID 已对应静态子节点时返回 `NULL`。`delete_node` 遇到静态节点返回 `EPERM`。`stop/delete` 会释放仍连接的动态节点，并清除静态节点的 `owner/next`。

ID 0 是内部 root 节点：在 RTU 中用于广播业务回调，在 TCP 中对应 Unit ID 0。RTU 普通单播 ID 为 `1..247`，`248..255` 被拒绝；TCP 可注册完整的 `uint8_t` Unit ID。未注册的 ID 被静默忽略。同一个静态节点不能同时挂到多个从站实例。

`modbus_slave_root_init/create/stop/delete` 和 `modbus_slave_add_node/remove_node/delete_node` 可用于需要独立节点注册表的高级集成。高层 RTU/TCP 从站已经包装这些接口，不应把同一节点同时交给高层从站和独立 root。

## 从站业务回调

`on_read` 和 `on_write` 接收调用期有效的 `struct modbus_message`。`on_read` 把结果写入 `message->data`；`on_write` 读取 `message->data` 并提交业务写入。`message->id`、`message->addr` 和 `message->cmd` 标识当前标量操作。不得保存消息指针。

节点回调和从站配置中的 root 回调都可以为 `NULL`。对应单播服务没有回调时返回异常 `01`；RTU 广播始终不响应。回调错误按下表转换为 Modbus 异常：

| 回调错误 | Modbus 异常 |
|---|---|
| `ENOTSUP`、可用时的 `ENOSYS` | `01` Illegal Function |
| `EFAULT`、可用时的 `ENOENT/ENXIO` | `02` Illegal Data Address |
| `EINVAL`、可用时的 `ERANGE/EMSGSIZE` | `03` Illegal Data Value |
| 其他错误或 `ENODEV` | `04` Slave Device Failure |
| `EAGAIN` | `05` Acknowledge |
| `EBUSY` | `06` Slave Device Busy |
| 可用时的 `EINVAL` | `08` Memory Parity Error |
| 可用时的 `ENETUNREACH` | `10` Gateway Path Unavailable |
| 可用时的 `ENODEV` | `11` Gateway Target Failed |

FC0F、FC10 和 FC17 会先完成整帧长度、数量、byte count、地址范围和必要填充位校验，再逐地址调用标量回调。FC17 先执行全部写回调，再执行读回调，两个阶段的 `message->cmd` 都是 `MODBUS_READ_WRITE_REGS`。

多元素业务回调不是事务。第 N 个回调失败时，前 N-1 个成功回调的外部副作用不会由组件回滚。需要原子性的应用必须在业务存储层自行实现暂存和提交。

## RTU 公共子模块

只需要计算标准 Modbus RTU CRC16 时，包含 `modbus_rtu.h` 并链接 `modbus_rtu.c`，调用 `modbus_crc(data, len)`。返回值是主机端序数值；RTU 帧尾在线上使用低字节在前。`data` 仅在调用期间借用，只有 `len==0` 时才允许为 `NULL`。

`modbus_rtu.h` 还公开 packed 线格式和 `union modbus_rtu_buffer`，供需要检查协议帧的集成层使用。多字节协议字段仍必须经过 `base.h` 的端序宏解释，不应把 packed 成员当作主机端序数值。

## RTU 主站调用

初始化和发起请求的基本形式如下：

```c
struct modbus_rtu_master master;
struct modbus_rtu_master_config config = {
    .interval = 4U,
    .on_send = serial_send,
    .on_completion = request_completed,
};

error_t error = modbus_rtu_master_init(&master, &config);
```

完整运行顺序为：

1. 设置非零 `interval`、必填 `on_send` 和可选 `on_completion`，调用 `modbus_rtu_master_init`。
2. 填写 `struct modbus_execute`，调用 `modbus_rtu_master_execution`。请求在 `on_send` 中同步交给应用传输层。
3. UART 或 DMA 收到任意长度字节块时调用 `modbus_rtu_master_on_recv`。
4. 定期调用 `modbus_rtu_master_on_step(self, elapsed_us)`。最后一个字节后的累计静默时间达到 `interval` 后，组件才校验并解析响应。
5. 成功、已关联响应中的协议错误、Modbus 异常或超时进入终态，并在配置了回调时调用一次 `on_completion(self, error)`。错误 Slave ID 或 CRC 的帧被忽略，主站继续等待有效响应或超时。
6. 不再使用或需要静默取消活动请求时调用 `modbus_rtu_master_stop`；动态对象最后调用 `modbus_rtu_master_delete`。

主站同一时刻只允许一个活动请求，再次执行返回 `EBUSY`。完成路径会先清除活动状态，再调用 `on_completion`，因此完成回调可以启动下一笔请求。`stop` 静默取消请求，不保证产生完成回调；RTU `stop` 后对象可以再次发起请求。

RTU Slave ID 0 表示广播，只允许 FC05、FC06、FC0F 和 FC10。广播请求发送后立即以成功完成，不等待响应；广播读和 FC17 被拒绝。

## RTU 从站调用

典型初始化和静态节点注册如下：

```c
struct modbus_rtu_slave slave;
struct modbus_slave node;
struct modbus_rtu_slave_config config = {
    .interval = 4U,
    .on_send = serial_send,
    .on_read = NULL,
    .on_write = broadcast_write,
};

error_t error = modbus_rtu_slave_init(&slave, &config);
error = modbus_slave_node_init(&node, 1U, register_read, register_write);
error = modbus_rtu_slave_add_node(&slave, &node);
```

运行顺序为：

1. 设置非零 `interval`（微秒）和必填 `on_send`，调用 `modbus_rtu_slave_init`。
2. 初始化并注册所有需要处理的 Slave ID 节点；配置中的 `on_read/on_write` 服务于 ID 0 root。
3. UART 或 DMA 收到任意长度字节块时调用 `modbus_rtu_slave_on_recv`。每次非零接收都会重新开始帧间隔计时。
4. 定期调用 `modbus_rtu_slave_on_step(self, elapsed_us)`，其中 `elapsed_us` 为自上次调用以来经过的微秒数。间隔到期后组件把当前缓冲视为一帧，完成 CRC、长度、数量和地址校验，再分发业务回调并同步发送响应。
5. 需要清空接收状态和节点注册表时调用 `modbus_rtu_slave_stop`。恢复服务时重新注册静态节点、重新创建动态节点；动态主对象最终调用 `modbus_rtu_slave_delete`。

CRC 错误、截断帧、保留 ID 和其他无法形成合法请求的帧会被丢弃，缓冲在间隔到期后复位，下一帧仍可继续处理。两帧 RTU ADU 之间必须由调用方真实保留所配置的静默间隔；把两个完整帧无间隔地一次性交给 `on_recv` 会被当作一个无效帧。

广播写对 ID 0 root 执行业务回调但从不响应；广播读和广播 FC17 不执行。若应用不需要广播业务，应把 root 回调设为 `NULL`。

## TCP 公共子模块

`modbus_tcp_send` 使用调用方提供的 `union modbus_tcp_buffer` 构造 MBAP，并通过 `on_send` 同步发送一个 PDU。调用方提供 Transaction ID 和 Unit ID；PDU 长度必须为 `1..253`，总帧必须装入配置缓冲。该函数不拥有也不检查 socket 状态。

`modbus_tcp_recv` 是独立字节流重组器。调用方长期持有 `rx_buffer` 和 `rx_length`，把每次 `recv()` 得到的任意字节块传入；函数支持任意分片、粘包和一个输入块内的多个 ADU。完整 ADU 会同步传给 `handler(frame, frame_len, ctx)`，帧指针只在 handler 调用期间有效。

MBAP `Protocol ID` 必须为 0，`Length` 包含 Unit ID，其合法范围为 `2..254`，完整 ADU 大小为 `6 + Length`。公共重组器遇到非法 MBAP 时清空累计长度并返回 `EINVAL` 或 `EMSGSIZE`，但不管理连接；是否关闭、重建或继续使用流由直接调用者决定。高层 TCP 主从站采用更严格的致命停止策略。

## TCP 主站调用

初始化形式如下：

```c
struct modbus_tcp_master master;
struct modbus_tcp_master_config config = {
    .interval = 0U,
    .on_send = socket_send,
    .on_completion = request_completed,
    .on_disconnect = protocol_disconnected,
};

error_t error = modbus_tcp_master_init(&master, &config);
```

运行顺序为：

1. 每个已建立的 TCP 连接创建一个 `modbus_tcp_master` 实例，设置必填 `on_send/on_disconnect` 和可选 `on_completion`。
2. 调用 `modbus_tcp_master_execution`。组件自动分配 Transaction ID，从 1 开始递增并按 `uint16_t` 自然回绕。
3. socket 收到任意分片后调用 `modbus_tcp_master_on_recv`；组件自动处理分片、粘包和多个 ADU。
4. 周期调用 `modbus_tcp_master_on_step`，使非零 `execute.timeout` 生效。
5. 成功、异常响应、协议错误或超时通过可选 `on_completion` 结束当前事务。
6. socket 关闭或应用取消连接时调用 `modbus_tcp_master_stop`。该对象进入 stopped，重连后必须使用独立外部配置重新 `init` 才能继续。

TCP 主站同样是 single-flight，活动请求期间再次执行返回 `EBUSY`。Transaction ID 或 Unit ID 不匹配的完整 ADU 被视为无关响应并忽略；ID 已关联但功能码错误的响应以 `EINVAL` 终结当前请求。匹配响应还会校验精确长度、byte count 和写回显。`stop` 静默取消活动请求且不调用 `on_disconnect` 或 `on_completion`。

非法 Protocol ID、非法 MBAP Length 或声明 ADU 超过容量是致命流错误。实例先清除协议状态并进入 stopped，再同步调用一次 `on_disconnect(self, EINVAL/EMSGSIZE)`。回调只是状态通知，不会关闭 socket；应用应在回调返回后执行连接策略，并在重用实例前重新初始化。

## TCP 从站调用

每个已接受的 TCP socket/连接应对应一个独立 `modbus_tcp_slave` 实例：

```c
struct modbus_tcp_slave slave;
struct modbus_slave node;
struct modbus_tcp_slave_config config = {
    .on_send = socket_send,
    .on_read = unit_zero_read,
    .on_write = unit_zero_write,
    .on_disconnect = protocol_disconnected,
};

error_t error = modbus_tcp_slave_init(&slave, &config);
error = modbus_slave_node_init(&node, 1U, register_read, register_write);
error = modbus_tcp_slave_add_node(&slave, &node);
```

运行顺序为：

1. 设置必填 `on_send/on_disconnect` 和可选 Unit ID 0 root 业务回调，调用 `modbus_tcp_slave_init`。
2. 为该连接注册需要响应的 Unit ID 节点。
3. 把每次 `recv()` 得到的任意字节块传给 `modbus_tcp_slave_on_recv`。无需按 TCP 包边界或 Modbus ADU 边界拆分。
4. 完整请求通过校验后同步执行业务回调，并通过 `on_send` 返回使用同一 Transaction ID 和 Unit ID 的响应。
5. socket 关闭时调用 `stop`。重连后重新 `init` 并重新注册节点；动态对象最终调用 `delete`。

致命 MBAP 错误的 stopped 与 `on_disconnect` 语义和 TCP 主站一致。`on_disconnect` 不关闭 socket。TCP 从站当前没有公开内部 RX 尾地址接口，只接受外部接收块；需要零拷贝的底层集成可直接使用公共 `modbus_tcp_recv`，但必须自行实现从站业务分发。

多个 TCP 连接可以有独立协议实例。若它们访问同一业务寄存器或线圈存储，跨连接同步仍由应用负责。不要把同一个静态 `struct modbus_slave` 同时注册到多个连接实例，应为每个实例准备独立节点，或分别使用各实例的 Unit ID 0 root 回调。

## DMA 与内部缓冲直写

RTU 主站、RTU 从站和 TCP 主站提供 `*_buffer_size()` 与 `*_buffer_addr()`，可以避免把 DMA 或驱动接收数据再次复制：

1. 调用 `*_buffer_size()` 查询当前剩余容量。
2. 调用 `*_buffer_addr()` 获取当前可写尾地址。
3. 让 DMA 或驱动向该地址写入不超过剩余容量的字节。
4. 完成后把完全相同的地址和实际长度传给对应 `*_on_recv()`；组件识别该地址并直接提交长度。

返回指针只在下一次 receive、step/timer、stop、事务或相关状态操作前有效，不得缓存。除了完全相同的当前尾地址，任何与实例内部缓冲重叠的输入指针都不受支持。TCP 从站没有这一高层接口。

直接使用 `modbus_tcp_recv` 时也可把 `&rx_buffer.bytes[rx_length]` 作为输入地址提交已经写入的字节，调用方必须保证 `rx_length`、`rx_size` 和输入长度一致且不越界。

## 并发、重入与回调限制

- 组件不包含锁或临界区。同一实例不能由线程、任务和 ISR 并发访问；调用方必须在组件外串行化。不同实例可独立运行。
- 高层 `on_send` 和从站业务回调没有用户 `ctx` 参数。多实例应用需要使用每实例专用包装回调、由传输层绑定当前连接，或在应用侧维护可安全查询的映射。公共 `modbus_tcp_recv` 的 handler 例外，它显式提供 `ctx`。
- 主站状态在调用 `on_send` 前已经提交，因此 `on_send` 可以同步把响应送入对应主站的 `on_recv`。除这一条路径外，发送回调内不得调用同实例的生命周期或其他协议 API。
- 主站在调用 `on_completion` 前已经清除活动事务，因此可以从完成回调发起下一请求；不能在回调内对同一实例执行 `init/stop/delete`。
- 从站业务回调和发送回调执行期间，不得对同一实例调用 receive、step、init、stop、delete 或节点注册表接口。
- 所有帧、PDU、消息和内部缓冲指针都只在所属同步回调期间有效，除非公共接口明确把存储所有权交给调用方。

## 错误处理与恢复

公共 API 使用 `errno.h` 风格的 `error_t`。调用方至少应区分以下类别：

| 错误 | 常见含义 | 恢复方式 |
|---|---|---|
| `EINVAL` | 参数、命令、数量、地址范围或配置无效 | 修正调用参数；未建立事务 |
| `EBUSY` | 主站已有活动事务 | 等待终态或显式停止 |
| `ETIMEDOUT` | 活动请求超时 | 由完成回调收尾，可发起下一请求 |
| `EINVAL` | 关联响应或 TCP MBAP/协议结构无效 | RTU 等待下一帧；TCP 致命流错误后重建连接策略并重新初始化 |
| `EMSGSIZE` | 输入或声明 ADU 超过缓冲 | 检查配置和传输分块；TCP 高层实例需重新初始化 |
| `ENODEV` | TCP 实例处于 stopped | 连接准备好后重新调用对应 `init` |
| `EPERM` | 尝试用 `delete_node` 释放静态节点 | 改用 `remove_node` |

RTU 帧级错误通常只丢弃当前间隔定界的帧，不会让实例永久停止。TCP 的 Protocol ID、MBAP Length 和容量错误会破坏字节流同步，因此高层实例采用致命停止；同一输入块中错误头之后的字节全部忽略。

主站接受标准异常码 1 到 11，但保留值 7 和 9 映射为 `EINVAL`。TCP 流级 MBAP 错误通过 `on_disconnect` 报告，已经关联的 Modbus 异常或 PDU 错误通过当前事务的 `on_completion` 报告，两者用途不同。

## 协议与实现限制

- 仅支持文档列出的九个功能码，不支持其他诊断、文件记录、设备标识或自定义功能码。
- RTU 主站和 TCP 主站都是 single-flight，不提供 TCP 并发 Transaction ID 槽或请求队列。
- RTU 广播只支持 FC05、FC06、FC0F 和 FC10，执行后不响应；广播读和 FC17 不执行。
- 多元素从站写回调逐项执行且不回滚，不提供事务原子性。
- 组件不配置串口、波特率、校验位、停止位、RS-485 GPIO 或 DMA，也不创建、关闭或重连 socket。
- `on_send` 没有返回值，底层发送失败不能直接成为当前协议调用的返回值。
- 高层回调没有通用用户上下文，同一回调服务多实例时需要应用建立绑定关系。
- 同一实例无锁，不保证线程安全、ISR 并发安全或生命周期重入安全。
- 小缓冲配置会拒绝部分协议数量合法但本地无法容纳的请求；最大功能范围应保留默认缓冲并在目标上验证对象内存占用。
- TCP 从站没有高层 DMA 尾地址接口；TCP 每个连接需要独立协议实例和节点注册表。
- RTU 依赖调用方正确提供帧间静默时间；无间隔粘连的 RTU 帧无法像 TCP ADU 一样自动拆分。
- 真实 UART 时序、RS-485 电气行为、socket 栈、RTOS/ISR 竞争、物理目标板和真实大端硬件不属于当前已验证环境。

## 线格式与实现约束

RTU/TCP 固定线格式使用 `#pragma pack(push, 1)` / `#pragma pack(pop)`，并通过 `_Static_assert` 固定尺寸和关键偏移。实例直接拥有 packed union 缓冲，不保留临时调用方缓冲视图。完整多字节字段使用 `CPU_TO_BE16/BE16_TO_CPU` 或 `CPU_TO_LE16/LE16_TO_CPU`；协议位字段使用 `base.h` 的宽度匹配宏。

接收路径在业务副作用前依次校验公共状态、传输包络、精确长度、数量、地址运算、byte count、填充位和事务关联。读输出只在完整响应验证成功后提交；从站只有在完整请求验证后才进入业务回调。

## SIL 压力门禁

RTU 与 TCP 各自固定执行至少 `1,000,000,000` 次确定性随机字节流输入，覆盖无约束随机内容、随机分片、粘包或帧间隔、合法基线随机替换与插入、长度和 byte count、关联键、计时边界及拒绝后的合法帧恢复。

计入异常的变异必须明确违反 CRC、精确长度、Protocol ID、byte count、Unit ID、Transaction ID 或回显字段等不变量。门禁要求无崩溃、内存破坏、错误完成、错误业务副作用或解析死状态，并满足 `injected == detected`、`missed == 0`。完整测试证据和残余硬件风险记录在 `SIL_REPORT.md`。
