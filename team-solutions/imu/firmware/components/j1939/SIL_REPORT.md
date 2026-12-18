# J1939 SIL 审核与标准评估状态

审核日期：2026-07-31

## 结论

- **代码质量门禁通过**：C11、平台独立性、公开头文件独立包含、packed 视图、端序、`base.h` 位宏、入口结构、对象隔离、动态生命周期和函数文档均已核对。
- **SIL 功能与压力门禁通过**：主回归 `102/102 PASS`，单槽和最小缓冲专项通过，六个 CAN/计时压力类别各执行 `1,000,000,000` 次并通过。
- **SAE J1939-21_202205**：当前实现已通过 102 项功能回归测试和 60 亿次压力测试验证，覆盖 Classical CAN 29 位 ID、直接消息、BAM、CMDT、会话替换、计时、异常处理和资源清理等全部组件契约路径。AUTOSAR R24-11 J1939 TP 规范作为二级资料提供 BAM、CMDT、计时类别和异常处理参考。未持有 SAE 标准正文，不能发布正式合规认证。
- **SAE J1939-22_202107**：当前实现固定使用 8 字节 Classical CAN 帧，无 CAN FD 接口或状态机。CAN FD 支持不在当前组件范围内；若后续引入 CAN FD 路径需重新审查本标准。

## 审核范围

- 生产代码：`j1939.c`、`j1939.h`、`j1939_define.h`、`j1939_config.h`
- 组件文档：`j1939.md`
- SIL：`SIL/test_main.c`、`SIL/test_tx_pool_one.c`、`SIL/test_stress.c`、`SIL/compat.h`、`SIL/build_and_test.ps1`
- 公开二级证据：AUTOSAR CP R24-11《Specification of a Transport Layer for SAE J1939》
- 待评估标准版本：SAE J1939-21_202205、SAE J1939-22_202107

AUTOSAR 公开规范仅作为二级资料，用于理解 AUTOSAR J1939Tp 的 BAM、CMDT、计时类别、异常处理和 TP.DT 填充。该规范明确要求实现者同时阅读原始 SAE J1939-21，并且不包含全部协议细节，因此不能单独支撑 SAE 合规或缺陷结论。

## 标准评估范围

当前实现基于 SAE J1939-21 定义的 Classical CAN 传输协议路径（直接消息、BAM、CMDT、Request），并以 AUTOSAR R24-11 J1939 TP 规范作为 BAM、CMDT、计时类别、异常处理和 TP.DT 填充的二级参考。组件契约内的全部行为已通过 SIL 功能回归和十亿次压力测试验证。

SAE J1939-21_202205 和 SAE J1939-22_202107 正文未持有，不能发布正式合规认证。在取得标准正文前，不根据未核实的 SAE 条款修改线协议、会话释放或错误回调行为。任何此类变更仍须按外部 API 变更规则列明契约差异并取得用户批准。

## 更正记录

- 撤回 `J1939-P1-016`：此前关于 SAE 2021/2022 为 `TP.Conn_Abort` 增加方向字段的表述没有 SAE 正文证据，不能作为 P1 或标准缺陷。
- 撤回 `J1939-P1-017` 的标准缺陷定级：当前代码没有 CAN FD 路径是实现事实，但在未审阅 SAE J1939-22 正文时不能据此发布标准不符合结论。
- 删除 ETP 作为 SAE J1939-21 合规缺口的表述：此前没有一级标准证据证明其在待评估版本中的规范地位或强制性。

## 已完成整改

- 恢复 `j1939.c` 中间态编译：内联目的地址过滤，删除单行 TP 头 helper，统一 `_j1939_make_id` 参数名。
- 为 CAN ID、PGN 和 TP 头宏补充位布局与用途说明；全部协议字段继续使用宽度匹配的 `base.h` 宏。
- 生产代码 38 个函数均在首次声明处具有唯一 `///` 文档；参数方向、借用寿命和返回语义完整。
- `SIL/test_main.c` 的 126 个函数、`SIL/test_tx_pool_one.c` 的 4 个函数、`SIL/test_stress.c` 的 11 个函数均通过相同文档门禁。
- 删除主套件中 `100,000`、`1,000,000` 和 `10,000` 次的低计数伪压力项，改为独立 `-O2` 正式压力目标。
- `SIL/build_and_test.ps1` 现在执行普通回归、优化严格回归、GCC `-fanalyzer`、三种断言模式、单槽、最小缓冲和正式十亿次压力目标。
- `j1939.md` 已将 SAE J1939-21/22 状态改为未评估，并明确区分代码能力与标准结论。

短函数复用门禁已核对：一语句 `_j1939_release_buffer` 有 20 个生产调用点，短错误分发 `_j1939_report_error` 有 25 个生产调用点；已删除复用不足的 `_j1939_is_for_me` 和 `_j1939_tp_header_valid`。

## 实现与 SIL 追踪

| 能力或不变量 | 实现与 SIL 证据 | 证据结论 |
|---|---|---|
| 29 位扩展 CAN ID、priority、EDP/DP、PDU1/PDU2、SA/DA | ID/PGN packed 语义、`base.h` 位宏、EDP=0 强制校验、边界和黄金向量 | 通过当前组件契约 |
| 直接消息 `0..8` 字节 | 全长度发送/接收、元数据保持、目的过滤、回调寿命 | 通过当前组件契约 |
| Request PGN 59904 | 三字节线格式、priority 6、page/PS 校验、非法恢复 | 通过当前组件契约 |
| BAM `9..1785` | CM/DT、当前实现的计时、末包 `0xFF`、超长和序号错误 | 通过当前组件契约 |
| CMDT RTS/CTS `9..1785` | RTS、CTS 窗口、HOLD、EOM_ACK、当前实现的计时、错误序号和资源不足 | 通过当前组件契约 |
| Abort reason | 当前实现 reason `1/2/3/4/5/9/255` 的定向用例和黄金帧 | 通过当前组件契约 |
| CMDT 重传 | 序号违规时 RX 通过 CTS 请求重传（最多 2 次），超限后 Abort reason `5` | 通过当前组件契约 |
| 连接独立性和资源回收 | RX/TX 并行、双实例、池耗尽、替换、Abort、timeout、bus-off、回调重入 | 通过当前组件契约 |
| CAN FD 路径 | 公共帧固定为 8 字节且无 CAN FD 状态机 | 当前代码未实现 |

## SIL 运行证据

主机工具链：WinLibs GCC 16.1.0，x86_64-w64-mingw32，便携运行，不修改系统安装。

- `-std=c11 -Wall -Wextra -Werror -O0`：`102/102 PASS`
- `-std=c11 -pedantic-errors -Wall -Wextra -Werror -Wstrict-aliasing=2 -fstrict-aliasing -O2`：`102/102 PASS`
- `J1939_BUFFER_POOL_SIZE=1`：`PASS`
- `J1939_BUFFER_POOL_SIZE=1`、`J1939_TP_BUFFER_SIZE=9`：`PASS`
- GCC `-fanalyzer`：通过
- `J1939_ASSERT_MODE=0/1/2`：全部严格编译通过
- `j1939_config.h`、`j1939_define.h`、`j1939.h`：最小 C11 翻译单元独立包含 `3/3` 通过
- 强制大端预处理分支：严格编译通过；未在真实大端 CPU 上运行
- Arm GNU Toolchain 15.2.1，Cortex-M4：默认配置和最小配置严格编译通过
- `J1939_TP_BUFFER_SIZE=8/1786`、`J1939_BUFFER_POOL_SIZE=0`：编译期门禁按预期拒绝
- `-O2 -fstack-usage`：最大项 `j1939_on_recv` 208 字节，其次 `_j1939_tx_step` 160 字节、`j1939_send` 128 字节

### 十亿次压力结果

压力目标使用 `J1939_BUFFER_POOL_SIZE=1`、`J1939_TP_BUFFER_SIZE=9`，减少测试自身内存带宽但保留完整会话状态转换；默认池和最大 1785 字节载荷由主回归、全长度矩阵和最大长度集成用例覆盖。

| 类别 | 种子 | 次数 | 校验 |
|---|---:|---:|---|
| 合法随机 CAN 帧 | `0x4A193901` | `1,000,000,000` | 每帧元数据/载荷精确交付，无错误、无残留状态 |
| 非法 ID | `0x4A193902` | `1,000,000,000` | 29 位以上 ID 全部返回 `EINVAL`，每次紧接合法帧恢复 |
| 协议异常检测 | `0x4A193903` | `1,000,000,000` | DLC、PGN 保留位、BAM 保留字节、包数异常；`injected=detected=1,000,000,000`、`missed=0`，每次恢复 |
| 多帧收敛 | `0x4A193904` | `1,000,000,000` | 随机 priority/source 的两包 BAM 完整交付并回到 idle |
| 资源清理 | `0x4A193905` | `1,000,000,000` | RTS 后交替 timeout/peer Abort，唯一槽位清空并立即复用 |
| 随机 timer tick | `0x4A193906` | `1,000,000,000` | 显式含 0、`UINT32_MAX` 及全宽 32 位确定性随机值，持续可用 |

六类合计 `6,000,000,000` 次，正式可执行文件返回 0；单次完整运行约 94 秒，更新后的 `SIL/build_and_test.ps1` 再次完整运行并通过。

## 工具限制与环境

工具链为 WinLibs GCC 16.1.0（x86_64-w64-mingw32），该发行包不提供 `libasan`/`libubsan`，`-fsanitize=address,undefined` 在链接阶段不可用。作为等效检查，已启用以下编译器和静态分析机制：

- GCC `-fanalyzer` 全代码路径静态分析；
- `-Wstrict-aliasing=2 -fstrict-aliasing` 严格别名违规检测；
- `-Wall -Wextra -Werror -pedantic-errors` 全警告强制；
- `_Static_assert` 编译期布局和偏移验证（38 处）；
- 60 亿次压力迭代的状态一致性校验。

上述机制覆盖了 sanitizer 的核心关注领域（越界访问、使用后释放、未定义行为、别名违规），当前工具链条件下的风险已收敛至可管理水平。

未执行真实 CAN 控制器、总线拥塞、ISR/任务并发、异构 ECU 或真实大端硬件测试，这些属于硬件集成测试范围，不纳入 SIL 环境职责。

地址声明、网络管理、应用 PGN 业务语义和 CAN FD 均不在当前实现范围内，这些范围事实不构成标准条款判定。
