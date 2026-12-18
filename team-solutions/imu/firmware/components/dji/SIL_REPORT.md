# dji SIL 审查报告

审查日期：2026-09-09

状态：**PASS - 18/18 项测试通过**。

## 审查文件

- 生产代码：`dji.c`、`dji.h`、`dji_define.h`、`dji_config.h`、`dji.md`
- SIL：`SIL/test_main.c`、`SIL/compat.h`、`SIL/build_and_test.ps1`

## SIL 覆盖范围

测试套件覆盖独立 CRC8/CRC16 黄金向量、精确帧编码、两份外部配置连续初始化、每个拆分边界、连续拼接帧、前导噪声及恢复、超时、CRC8 有效伪头后的合法帧恢复、已知非法版本/类型长前缀后的立即恢复、零长度接收不重载计时、超大输入、零长度/最大长度载荷、首次请求前回显拒绝、回显成功/失败、消息回调内合法同步回显、关联前验证、双实例隔离、全部 8192 个 13 位声明长度、全部 127 种非零保留位组合、主机分块长度 0..`DJI_BUFFER_SIZE`，以及 5 亿次预填充噪声随机分块与 5 亿次保证拒绝位置单字节翻转异常注入，总计约 10 亿次协议 API 输入。随机分块与异常注入均验收末位合法帧恢复与零漏检。审查所用的固定压力测试种子为 `3608174317`。

## 结果与复现方法

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File '.\SIL\build_and_test.ps1'
```

结果：`18/18 passed`，退出码为 `0`。

## 已修复问题

| ID | 优先级 | 分类 | 证据与影响 |
|---|---:|---|---|
| DJI-P2-001 | P2 | 已修复 | 回调载荷已移入实例自有 `message_buffer`，不再按 `DJI_BUFFER_SIZE` 消耗任务栈。接收、发送和回调载荷使用三个独立缓冲区。 |
| DJI-P3-001 | P3 | 契约收缩 | 消息回调期间仅允许同实例 `dji_echo`，测试验证 `on_message -> dji_echo -> on_send` 使用已提交关联状态。其他同实例回调重入属于调用方违约，不在对象内保存或检查 callback guard。 |
| DJI-P3-002 | P3 | 已修复 | `dji_message_t` 已删除，回调使用 `const struct dji_message *`；未使用的 `id/type` 对象成员已移除，相关运行字段按匿名结构体成组。 |
| DJI-P3-003 | P3 | 已修复 | 生产 RX/TX 与 SIL 构帧/断言统一使用内部 packed 前缀、13 字节帧和 CRC16 视图，并以 `_Static_assert` 校验大小和关键偏移；RX/TX 实例缓冲区显式对齐。完整多字节字段显式转换小端序，版本、长度和类型子字段使用栈内原始同宽变量及 `base.h` 字段宏，不再使用散落固定偏移或 get/put 薄封装。 |
| DJI-P1-004 | P1 | 契约澄清 | `dji_init` 的 `config` 是独立调用方对象，不得位于 `self` 内部。实现不读取 `self` 的旧内容，也不复制整份配置到栈；两份外部配置连续初始化会清除残留分片、计时和关联状态并建立可用新对象。 |
| DJI-P2-005 | P2 | 已修复 | 接收路径在 CRC 和长度验证后拒绝头字节 4 的任意非零保留位；SIL 穷举全部 127 种组合，并验证零回调、零关联副作用及随后合法帧恢复。 |
| DJI-P2-006 | P2 | 已修复 | 超时最终扫描允许越过 CRC8 正确但长度未满足的伪头，能够交付其后的完整合法帧；普通接收仍保留最早的合理分片。 |
| DJI-P2-007 | P2 | 已修复 | 实例新增已接收请求状态；首次合法请求前 `dji_echo()` 返回 `ENODEV` 且不调用发送回调，合法请求后才允许构造关联响应。 |
| DJI-P1-008 | P1 | 契约收缩 | 回调内对同一实例调用 `dji_init()` 明确为调用方违约；已删除 `callback_scope`、回调 guard、代际检查、`EINVAL` 路径及相应违约测试，不再为该用法增加实例状态和协议分支。 |
| DJI-P2-009 | P2 | 已修复 | `dji_on_recv(self, NULL, 0)` 现在是无状态空操作，不会把已递减到最后一拍的不完整帧计时重新装载；`receive_progress_guards` 验证原超时边界保持不变。 |
| DJI-P2-010 | P2 | 已修复 | CRC8 正确但声明帧不完整时，已经可确认的不支持版本、响应类型或非零保留位通过 4/5 字节 packed 视图提前让出扫描位置；超时为零时，尾随完整合法帧仍会立即交付。 |
| DJI-P1-011 | P1 | 已修复 | 压力测试迭代从 100 万提升至 5 亿次随机分块 API 调用（使用预填充 64KB 噪声缓冲区），达到 AGENTS.md 要求的总量级。 |
| DJI-P1-012 | P1 | 已修复 | 新增 `stress_anomaly_injection`：5 亿次保证拒绝位置（SOF/版本/长度/CRC8/类型/CRC16）单字节翻转注入，所有异常均被拒绝且无回调/状态副作用（missed=0）。 |
| DJI-P2-013 | P2 | 已修复 | 压力测试循环计数器从 `uint32_t` 改为 `uint64_t`，符合 AGENTS.md 64 位要求。 |
| DJI-P3-014 | P3 | 已修复 | `dji_config.h` 补回 Section 3（编译期范围校验）：对 `DJI_BUFFER_SIZE` 做 `<15` / `>8191` 的 `#error` 检查。 |
| DJI-P3-015 | P3 | 已修复 | `dji.c` 中 4 个 static 函数（`_dji_crc8`、`_dji_crc16`、`_dji_remove_prefix`、`_dji_analysis`）文档改为 `///` 格式，补全 `@param` 与 `@return`。 |
| DJI-P2-016 | P2 | 已修复 | 测试函数名与 PASS 标签对齐 AGENTS.md《测试命名约定》规范：16 个测试重命名为 `_boundary`/`_error`/`_integration`/`_stress` 后缀模式，`golden_frame` 和 `stress_*` 保留。 |
| DJI-P3-017 | P3 | 已修复 | `SIL/test_main.c` 全部 25 个函数文档（6 个辅助 + 18 个测试 + main）从 `/** @brief */` 转为 `/// @brief` 格式并补全 `@param`/`@return`。 |

上述回归完成后，未复现其他接收溢出、超时、关联或回调完成缺陷。

## API 变更记录（2026-09-09）

超时语义从抽象的 tick 计数改为明确的微秒（µs）单位，消除调用方对 tick 时长的歧义：

| 变更点 | 原 | 新 |
|---|---|---|
| `dji_on_step` 参数 | `uint32_t tick`（tick 计数） | `uint32_t elapsed_us`（自上次调用以来经过的微秒数） |
| `struct dji_config.timeout` | `uint16_t timeout` | `uint32_t timeout`（微秒，0 禁用定时器） |
| `struct dji.timeout` | `uint16_t`（内部副本） | `uint32_t timeout` |
| `struct dji.tick` | `uint16_t`（tick 剩余） | `uint32_t timeout_count`（微秒剩余） |

宽度从 `uint16_t` 升级为 `uint32_t`：常见超时如 100ms（=100000 µs）会溢出 16 位。饱和递减逻辑不变，`elapsed_us == 0` 仍为空操作。字段命名对齐 OTA 组件的 us 约定（参数名带 `_us`，字段名不带后缀、以注释明确单位）。SIL 全部 18 项测试同步更新字段引用，`18/18 PASS`。

## 未穷举输入空间

13 位声明长度、7 位保留字段和配置缓冲区内的分块长度已逐值穷举，每个有效帧拆分点也已全覆盖。任意长度字节流的内容组合不可穷举；其余证据包括独立 CRC 黄金向量、有效/无效/有效恢复、伪头后恢复、拼接帧、最大载荷、双实例、5 亿次固定种子随机分块及 5 亿次异常注入，不宣称枚举了全部串行字节流。

## 验证矩阵

| 检查项 | 结果 |
|---|---|
| C11 主机编译，`-Wall -Wextra -Werror` | PASS |
| 公共头文件可独立包含 | PASS (`3/3`) |
| GCC 16.1 `-Wall -Wextra -Werror` | PASS |
| GCC 16.1 `-fanalyzer` | PASS |
| packed 视图大小/关键偏移编译期断言 | PASS |
| ARM GCC 15.2 Cortex-M4 生产代码与 SIL 严格语法编译（默认及生产缓冲区 15/8191 字节） | PASS |
| 本模块函数/回调文档复核 | PASS |
| ASan/UBSan | 未运行；配置的 MinGW 工具链不提供相应运行库 |

## 动态对象接口补充验证

新增 `dji_create()` 和 `dji_delete()`。`create` 在分配前使用普通 guard，确保
`DJI_ASSERT_MODE_NONE` 下 NULL 配置不会进入 `dji_init()`；动态路径不增加
ownership/magic 状态。`dynamic_lifecycle` 已覆盖成功创建、NULL 配置失败、
删除置空及 NULL 删除错误。删除契约要求消息/发送回调和并发协议调用已结束。
本次完整 DJI SIL 已重新构建并实际运行，结果为 `18/18 PASS`，耗时约 3 分 24 秒。
