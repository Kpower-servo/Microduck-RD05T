# Modbus RTU/TCP 软件在环与门禁报告

审查日期：2026-07-31

架构模式：协议族/传输变体

当前状态：**Unverified（硬件项）**。主机行为、ASan/UBSan、Arm 严格编译与目标链接、RTU/TCP 各 `1,000,000,000` 次压力运行均已在本轮通过；物理板级运行和物理真实大端处理器运行没有可执行环境，因此不能发布包含硬件项的全量 `PASS` 结论。

声明支持：RTU 与 TCP 的 FC01、FC02、FC03、FC04、FC05、FC06、FC0F、FC10、FC17。

## 变更范围

本轮只整改实现风格、函数文档、SIL 观察能力、压力门禁和构建入口，没有修改公共函数名、函数签名、参数类型、公共结构布局、枚举值、配置宏含义、回调时序或协议行为。公共 API 兼容性保持不变，因此没有需要审批的旧到新契约差异。

主要整改如下：

- 生产源码、公共头和 SIL 函数统一使用唯一的 `///` 文档块；补齐 `@brief`、全部命名参数方向和非 `void` 返回契约。
- 私有函数使用单下划线模块前缀；移除低复用单行 helper，并把可终止分支改为 guard clause。
- 测试回调由空操作改为可观察记录器，断言发送、读写、完成、断开和状态清理结果。
- 删除原有百万级随机门槛，新增 RTU/TCP 各十亿次确定性字节流压力套件。
- 修正最小缓冲完成回调覆盖发送长度、RTU 变异位置越过有效帧尾、TCP 完整首段仍期待零完成计数三项 SIL 观察/生成错误；修正后重新执行完整统一入口。
- `SIL/build_and_test.ps1` 现在是唯一 CI 入口，包含主机行为测试、配置矩阵、公共头独立编译、Arm 编译、sanitizer 探测和十亿次压力运行；可通过 `MODBUS_SANITIZER_CC` 指定独立 sanitizer 编译器及运行库目录。
- 生产源码、公共头、SIL 测试和 `AGENTS.md` 的注释与文档正文均已统一为简体中文；函数名、类型名、结构体成员、宏常量、错误码、寄存器名、协议字段名、字符串字面量和 ASSERT 消息保持英文原样不变，Doxygen 标签本身也保持英文。翻译只涉及注释文字，未改动任何可执行代码、公共 API 或协议行为。

## 公共契约

从站节点仍只提供 `on_read/on_write` 标量业务回调。FC0F、FC10、FC17 在完整验证帧长、数量、byte count、地址范围和必要的填充位后才进入逐值回调。逐值回调不是事务性批处理；第 N 个回调失败时，前 N-1 个成功回调的外部副作用可能保留，组件不负责回滚。

RTU/TCP 主从站的 `on_send` 为必填；TCP 主从站的 `on_disconnect` 为必填。主站保持 single-flight，活动事务期间再次执行返回 `EBUSY`。TCP 致命流错误先清空协议状态并进入 stopped，再同步通知 `on_disconnect`；socket 生命周期仍由调用方管理。

## SIL 覆盖

常规套件覆盖以下类别：

| 套件 | 主要范围 |
|---|---|
| `test_main.c` | RTU 初始化、CRC、读写、广播、边界、超时、关联和恢复 |
| `test_modbus_tcp.c` | MBAP、分片、粘包、事务关联、异常、致命停止和重连 |
| `test_modbus_lifecycle.c` | 静态/动态对象、节点所有权、stop/delete 和缓冲视图 |
| `test_modbus_vectors.c` | 独立 CRC 黄金向量 |
| `test_modbus_function_matrix.c` | FC02/04/05、异常映射和支持功能矩阵 |
| `test_modbus_exhaustive.c` | 长度、功能码、MBAP 字段、恢复和多实例 |
| `test_modbus_regressions.c` | 重初始化、尾指针、广播、ADU/ID 边界和多元素数量 |
| `test_modbus_small_buffers.c` | RTU 8 字节与 TCP 12 字节最小缓冲 |

### 十亿输入压力门禁

`test_modbus_stress.c` 固定默认值 `MODBUS_STRESS_ITERATIONS=1000000000ULL`，并在值小于该门槛时用 `#error` 拒绝编译。构建脚本再次显式传入同一门槛，不提供低计数旁路。

RTU 每次迭代使用固定 seed 和 64 位计数器，组合覆盖 CRC 字节随机替换、随机位置插入、非法数量、无约束随机流、随机分片、从站帧间隔、主站 CRC/从站 ID 关联拒绝、随机响应和恢复。插入后重新计算 CRC；若随机碰撞仍合法，则修改线 CRC，确保计入异常的帧一定违反 CRC 不变量。替换和插入的内容、位置及操作长度均参与确定性随机生成。

TCP 每次迭代组合覆盖 Protocol ID 的随机替换/插入、FC10 quantity-derived byte count、无约束随机流、随机分片、粘连 ADU、错误 Transaction ID、主站响应分片、致命停止和重新初始化恢复。所有计入异常的用例在业务读写、输出提交和完成回调前验证拒绝结果。

两个协议的每次迭代都执行随机计时输入，并定期强制覆盖 `0` 和 `UINT32_MAX`。失败日志包含 seed、64 位迭代号、模块、基线、操作、位置、长度、注入值、目标不变量和观察结果。异常统计要求 `injected == detected` 且 `missed == 0`，每个拒绝路径后立即验证合法帧或文档规定的重新初始化恢复。

## 构建门禁

`SIL/build_and_test.ps1` 执行以下步骤：

- 主机 GCC 使用 `-std=c11 -Wall -Wextra -Werror -Wstrict-aliasing=2 -fstrict-aliasing` 构建并运行全部常规套件。
- 在 assert mode `0/1/2` 下严格编译全部 7 个生产 translation unit，并分别运行独立行为向量。
- 运行默认缓冲和 `MODBUS_RTU_BUFFER_SIZE=8`、`MODBUS_TCP_BUFFER_SIZE=12` 最小缓冲行为套件。
- 验证 `MODBUS_TCP_BUFFER_SIZE=261` 必须编译失败，并检查 `modbus_tcp_recv` 栈使用不超过 128 字节。
- 逐个验证 9 个公共头可在不注入 `compat.h` 的最小 C11 translation unit 中独立编译。
- 使用 `arm-none-eabi-gcc` 对生产源码、全部 9 个 SIL translation unit、三种 assert mode、最小缓冲和模拟大端条件分支执行严格编译。
- 主机编译器和运行库支持时，运行 ASan/UBSan 的 RTU、TCP 和生命周期套件；`MODBUS_SANITIZER_CC` 可指定与常规 GCC 不同的编译器。
- 最后以 `-O2` 构建并运行 RTU/TCP 各十亿输入压力门禁，任一失败均传播非零退出码。

## 实际验证结果

本轮使用 MinGW-W64 GCC 16.1.0、MSYS2 Clang 22.1.8 和 Arm GNU Toolchain 15.2.1。统一入口通过以下命令执行，耗时 290.6 秒并返回退出码 0：

```powershell
$env:MODBUS_SANITIZER_CC = 'C:\msys64\clang64\bin\clang.exe'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\SIL\build_and_test.ps1
```

本轮实际结果如下：

| 项目 | 结果 | 证据 |
|---|---|---|
| 7 个生产源码，assert mode `0/1/2` | PASS | Arm GNU Toolchain 15.2.1，C11/O2，`-Werror` |
| 7 个生产源码，最小 RTU/TCP 缓冲 | PASS | `MODBUS_RTU_BUFFER_SIZE=8`、`MODBUS_TCP_BUFFER_SIZE=12` |
| 7 个生产源码，模拟大端条件分支 | PASS | `-U__BYTE_ORDER__ -D__BYTE_ORDER__=__ORDER_BIG_ENDIAN__` |
| 9 个 SIL translation unit | PASS | Arm GCC C11，strict-aliasing，`-Werror` |
| 9 个公共头独立编译 | PASS | 未使用 `-include compat.h` |
| PowerShell 构建脚本语法 | PASS | PowerShell parser 无错误 |
| 旧 Doxygen 块和注释语言扫描 | PASS | `rg` 未发现 `/**`、`/*!`；`.c`/`.h` 与 SIL 测试注释已统一为简体中文（`SIL/build_and_test.ps1` 脚本注释保持英文，因脚本须为纯 ASCII 以兼容 Windows PowerShell 5.1 的 ANSI 解码） |
| 主机常规 SIL | PASS | 8 个套件合计 `98/98`；GCC 16.1.0，C11，`-Werror`，退出码 0 |
| assert mode `0/1/2` 行为向量 | PASS | 三种模式各 `1/1`，并严格编译 7 个生产源 |
| ASan/UBSan | PASS | Clang 22.1.8，`-fsanitize=address,undefined -fno-omit-frame-pointer`；RTU `18/18`、TCP `42/42`、生命周期 `6/6`，合计 `66/66` |
| RTU `1,000,000,000` 次压力运行 | PASS | seed `1381258545`；`injected=750000000`、`detected=750000000`、`missed=0`、`unconstrained=250000000`、`valid=1000000000` |
| TCP `1,000,000,000` 次压力运行 | PASS | seed `1413697585`；`injected=500000000`、`detected=500000000`、`missed=0`、`unconstrained=200000000`、`valid=300000000` |
| Arm Cortex-M4 最终链接 | PASS | 7 个生产源，`--specs=rdimon.specs`、`--fatal-warnings`；ELF32/ARM little-endian，text 19660、data 1884、bss 1016 字节 |
| 物理板级运行 | Unverified | PNP/USB 未发现 ST-Link、J-Link、CMSIS-DAP、DAPLink 或目标板；无权把模拟或链接结果记为板级运行 |
| 物理真实大端运行 | Unverified | 当前 AMD x86-64 主机实际为 little-endian；无真实大端处理器或已配置运行环境，QEMU/s390x 附加工具下载未完成 |

未执行的硬件项目不得从旧报告、模拟运行或历史运行继承 `PASS`。本轮软件统一门禁已由 `SIL/build_and_test.ps1` 退出码 0 证明；物理板级与真实大端状态单独保持 `Unverified`。

## 短函数复用证据

代码审查只保留以下不超过 3 个有效代码行的生产函数：

| 函数 | 生产调用点 |
|---|---|
| `modbus_slave_root_stop` | `modbus_slave_root_delete`、`modbus_rtu_slave_stop`、`modbus_tcp_slave_stop` |
| `_modbus_tcp_slave_fatal_stop` | TCP RX 缓冲已满、非法 Protocol ID、非法 MBAP Length、声明 ADU 超容量四个独立终止点 |

前者有 3 个独立生产调用点，后者有 4 个。测试调用、声明和定义未计入。其余低复用短 helper 已内联，SIL 回调保留的每条语句都对应可断言的观察结果。

## 文档审查

本轮检查了生产源码、公共头和 9 个 SIL translation unit 的函数文档：每个函数只有一个权威 `///` 文档位置；公共函数的文档位于头文件，定义处不重复；私有函数和测试函数在首次声明或定义前记录参数方向、生命周期和返回语义。回调字段说明了必填性、同步时机、参数寿命和禁止的同实例重入。

`modbus.md`、`modbus_node.md`、`modbus_rtu.md`、`modbus_rtu_master.md`、`modbus_rtu_slave.md`、`modbus_tcp.md`、`modbus_tcp_master.md`、`modbus_tcp_slave.md`、`AGENTS.md` 与本报告使用简体中文；生产源码、公共头和 SIL 测试中的代码注释同样使用简体中文，技术标识符（函数名、类型名、结构体成员、宏常量、错误码、寄存器名、协议字段名）保持英文原样不变。Doxygen 标签（`@file`、`@brief`、`@param`、`@return`、`@details`、`@note`、`@warning`、`@see` 等）本身保持英文，仅翻译其说明文字。`modbus.md` 负责模块综合概述和跨传输契约，各子文档逐项对照对应公共头和实现，补齐协议线格式、公开结构、函数参数与返回值、调用顺序、生命周期、DMA、错误恢复、并发重入和模块专属限制；文档没有引入公共 API 或协议行为变化。

## 合规分类

| 审查项 | 分类 | 依据 |
|---|---|---|
| 公共 API 兼容性 | Conforming | 本轮没有公共声明、布局、枚举、宏或可观察协议契约变化 |
| C11 风格、函数文档、头文件自包含 | Conforming | Arm `-Werror`、9 个独立头编译和注释扫描通过 |
| 支持的九个功能码行为 | Conforming | 当前最终代码的主机行为、功能矩阵、边界、拒绝与恢复套件均已执行并通过 |
| RTU/TCP 十亿输入门禁 | Conforming | 两个固定 seed 的完整十亿次循环均满足 `injected == detected` 且 `missed == 0` |
| ASan/UBSan 内存与未定义行为检查 | Conforming | Clang 22.1.8 下三套共 `66/66`，无 sanitizer 报告 |
| 物理平台与真实大端 | Unverified | Arm 最终链接已通过，但没有物理目标板、调试探针或真实大端执行环境 |
| 未声明的其他 Modbus 功能码 | Intentional feature gap | 文档只声明九个功能码；未知单播请求返回异常 `01`，主站拒绝未支持命令 |
| TCP 并发事务池 | Intentional feature gap | 公共契约明确为 single-flight，冲突返回 `EBUSY` |

本轮未发现生产代码的 Implementation defect 或 False success / misleading scope。执行压力门禁时发现的两项异常生成/边界期望问题和最小缓冲观测覆盖问题均属于 SIL 缺陷，已修复并由完整统一入口回归通过。

## 残余风险

- 未执行物理真实大端处理器和物理目标板运行；模拟大端条件编译、主机测试或 Arm 链接均不能替代这两项证据。
- 未在真实串口时序、socket 传输层、RTOS 或 ISR 并发环境中运行。
- 未穷举第 N 个 FC0F/FC10/FC17 标量回调失败后的应用前缀副作用，调用方不得假设协议层事务原子性。
- 声明支持的九个功能码不构成完整 Modbus 协议认证。
