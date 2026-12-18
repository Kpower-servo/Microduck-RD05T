# OTA 软件在环测试与合规审查报告

版本状态：**已解锁：2026-09-15 零步进契约修复，待提交后更新实现基准**

实现基准 Git 哈希：`53e2e5b0aba86ebc1f4bac17b7122bf671c53f2b`

审查日期：2026-07-20
架构模式：有状态单模块
历史基准状态：**PASS - 17/17 项 SIL 测试通过**；当前变更验证见文末。

## 审查范围

本次审查覆盖 `ota.c`、`ota.h`、`ota_config.h`、`ota_define.h`、
`ota.md` 及 `SIL/`。检查内容包括配置与实例所有权、状态转换、镜像范围、
连续包提交、回调失败、摘要校验、超时、中止/重启和多次资源复用。

## 缺陷修复闭环

| 编号 | 严重度 | 原问题 | 修复与回归证据 | 当前状态 |
|---|---|---|---|---|
| OTA-P1-001 | P1 | `ota_init` 在校验新配置前清空活动实例 | 先完成地址与必需回调校验，再提交新配置；`invalid_reinit_preserves_instance` 验证失败重初始化不改变活动对象 | 符合 |
| OTA-P2-001 | P2 | 擦除失败只改变状态，未完整释放传输字段 | `_ota_abort_transfer` 统一清除长度、进度、传输计时和摘要；失败后立即启动新传输通过 | 符合 |
| OTA-P2-002 | P2 | 存在合法旧镜像时，替换流程超时会重新进入 `WAIT`，与中止契约不一致 | PREPARE/BURN 超时统一调用 `_ota_abort_transfer`；合法旧镜像下的替换超时回归验证保持 `ENTER` | 符合 |
| OTA-P3-001 | P3 | `ota_config_t` 将借用值对象错误表示为指针句柄 | 删除配置指针 typedef；API 使用 `const struct ota_config *`，仅 `ota_t` 保留实例句柄 | 符合 |
| OTA-P2-003 | P2 | 初始化契约未证明旧 `self` 可为任意数据且有效重初始化建立全新状态 | `ota_init` 只验证独立外部配置，随后 `memset` 并赋值，不读取旧对象也不复制整份配置到栈；`external_config_reinit` 用两份外部配置验证旧传输字段全部清除并可完成新镜像 | 符合 |
| OTA-P1-002 | P1 | 零应用区基地址会使 MD5 返回失败，但调用路径仍比较未初始化摘要或进入 `CHECK` | 配置明确拒绝零基地址；初始化校验和摘要更新均检查 MD5 返回值，失败时不比较摘要、不提交状态；`config_range` 覆盖零基地址拒绝 | 符合 |
| OTA-P2-004 | P2 | `ENTER` 重验无有效镜像时返回成功但没有进入等待跳转状态 | `ota_jump_app` 仅在重验进入 `WAIT` 后返回 0，否则保持 `ENTER` 并返回 `ENODEV`；`enter_jump_revalidation` 覆盖失败和成功两条路径 | 符合 |
| OTA-P3-002 | P3 | 传输超时需要初始化后通过 setter 二次配置，`ota_enter_check` 名称与实际中止/进入行为不一致 | `app_timeout` 和 `transfer_timeout` 统一进入 `struct ota_config`；删除 `ota_transfer_timeout_set` 及各 API 的额外 timeout 参数；接口更名为 `ota_enter`，17 项 SIL 全量回归通过 | 符合 |

## SIL 证据

| 类别 | 结果与覆盖 |
|---|---|
| 初始化/公共参数 | NULL、零基/反向地址范围、缺少回调、有效/无效存储镜像、失败重初始化保留实例、两份独立外部配置连续初始化 |
| 状态机 | `ENTER -> PREPARE -> BURN -> CHECK -> WAIT`，ENTER 镜像重验成功/失败、乱序命令拒绝、中止、返回的 jump 回调和重启 |
| 镜像尺寸 | 对 `0..存储容量+1` 每个值逐一测试；本 SIL 存储容量为 64 字节 |
| 包范围 | 对尺寸 `1..64`、偏移 `0..65`、长度 `0..65` 的 278,784 组组合逐一验证提交或拒绝 |
| 数据完整性 | 独立 MD5 已知向量、镜像损坏、声明摘要损坏、不完整镜像 `ENODEV` |
| 失败恢复 | 擦除失败清理、写失败不推进、元数据失败保留 `CHECK` 并可精确重试 |
| 时间 | `app_timeout` 的 WAIT 精确边界、`transfer_timeout` 的 PREPARE/BURN 精确边界、擦除和每次成功写入从 config 重新计时 |
| 压力 | 10,000 次中止/重启/部分写入清理后仍可完成新镜像 |

## 合规状态

| 要求 | 状态 | 证据 |
|---|---|---|
| 实例所有权与配置提交 | 符合 | 全部可变状态位于 `struct ota`；只校验独立外部配置，清空实例后按值赋值，无旧状态读取和文件级可变上下文 |
| 固定超时配置 | 符合 | APP 等待和传输空闲超时均在 `struct ota_config` 中一次性配置；无运行期 timeout setter，init/create/jump API 无重复 timeout 参数 |
| 地址与长度安全 | 符合 | 拒绝无法交给 MD5 指针接口的零基地址；包含式应用区限制为 `uint32_t`，并使用减法上界避免加法绕回 |
| 顺序提交 | 符合 | `offset == firmware_written`，非末包四字节对齐，失败回调不推进 |
| 验证后提交元数据 | 符合 | 全部字节写入后方可计算 MD5，`CHECK` 后方可写元数据 |
| 回调寿命与重入 | 符合 | 配置注释声明同步性、必需性、数据寿命，并明确同实例重入和生命周期操作由调用契约禁止；组件不为违约调用增加运行状态 |
| 多实例隔离 | 符合（代码与实例状态） | 无隐藏静态状态；SIL 回调观测为测试夹具全局量，不属于组件状态 |
| 固件真实性认证 | 有意功能缺口 | 组件只提供 MD5 意外损坏检测；签名、防回滚、密钥和传输认证明确由调用方负责 |

## 构建与文档审查

- MinGW GCC 16.1.0：`-std=c11 -Wall -Wextra -Werror -DOTA_ASSERT_MODE=1`，
  SIL 与生产源均 PASS。
- Arm GNU Toolchain 15.2.1：相同严格告警参数，生产源 PASS。
- `OTA_ASSERT_MODE=NONE/RETURN/LOOP` 三种配置均完成 GCC 严格编译。
- `ota_config.h`、`ota_define.h`、`ota.h` 均通过 GCC 与 Arm 独立包含检查。
- 公共 API 的参数方向、单位、返回值、配置借用/复制关系和回调寿命已复核；
  全部测试私有函数具有简体中文 Doxygen 简述，源码、测试与脚本注释均符合各自要求。
- `ota.md` 已记录五个状态的进入/离开条件、运行字段有效期、接口状态矩阵、
  精确计时边界、失败后的保留/清理结果以及跳转回调不返回的调用限制。

### 审查后重验证 (2026-08-01, MinGW GCC 8.1.0)

代码变更后使用 MATLAB MinGW GCC 8.1.0 完成全量回归：

- **SIL 测试**: `17/17 PASS` (`-std=c11 -Wall -Wextra -Werror -DOTA_ASSERT_MODE=1`)
- **三种断言模式**: `NONE` / `RETURN` / `LOOP` 严格编译全 PASS
- **公共头独立包含**: `ota_config.h` / `ota_define.h` / `ota.h` 全 PASS

## 未验证项与残余风险

- 当前 MinGW 未提供 `libasan`/`libubsan`，因此 ASan/UBSan 状态为
  **未验证**；链接器明确报告 `cannot find -lasan` 和
  `cannot find -lubsan`（MSYS2 ucrt64 GCC 16.1.0 与 MATLAB MinGW GCC 8.1.0
  均不附带 sanitizer 库）。
- 未在真实 Flash 上验证擦除粒度、写入对齐、电源中断、磨损、cache 刷新、
  向量表/MSP 切换和跳转不返回行为；这些属于目标硬件集成验证。
- MD5 不提供真实性、抗篡改或防回滚保证。产品在调用 `ota_jump_app` 前必须
  完成可信签名、版本策略和启动地址验证，否则不能将本报告解释为安全启动认证。

## 动态对象接口补充验证

新增 `ota_create()` 和 `ota_delete()`。`create(config)` 在分配前用普通 guard
拒绝 NULL 配置，随后只调用统一 `ota_init(self, config)`；`delete` 仅用于调用方保证静止的动态
对象，且不释放或擦除借用 Flash。`dynamic_lifecycle` 覆盖创建、NULL/无效
配置失败、静止态删除置空、NULL 删除错误及 Flash 所有权。
本次主机 SIL 实际结果为 `17/17 PASS`。

## 审查后合规修复 (2026-08-01)

| 编号 | 优先级 | 问题 | 修复 | 状态 |
|---|---|---|---|---|
| POST-P3-001 | P3 | `ota.c` + `SIL/test_main.c` 共 31 处 `/** @brief */` 注释风格 | `replace_all`: `/** @brief ` → `/// @brief `，同步清理尾部 ` */` | 已修复 |
| POST-P3-002 | P3 | `_ota_call_jump_app` 有效行数 3，仅 1 个生产调用站点 | 内联到 `ota_on_step()`，移除函数定义和无用 `result` 局部变量 | 已修复 |
| POST-P3-003 | P3 | `test_main.c` 的 `main()` 注释风格 | 随 POST-P3-001 一并修复 | 已修复 |

三项均为 P3 文档/结构级别，不影响状态机行为。当前环境无 GCC 工具链，
修改后 SIL 测试待重新编译验证。

## 状态机改进 (2026-08-01)

| 编号 | 改进 | 修改文件 | 说明 |
|---|---|---|---|
| IMP-001 | Flash 对齐可配置 | `ota_config.h` + `ota_define.h` + `ota.c` + `test_main.c` | 新增 `flash_alignment` 配置字段和编译期校验，替换硬编码 4 字节对齐 |
| IMP-002 | 查询函数副作用消除 | `ota.c` | `_ota_is_app_firmware_valid` 不再写入 `self->firmware_{length,md5}`，由 `_ota_reset_runtime` 显式加载 |

## 超时单位改为微秒 (2026-08-03)

公共接口变更：`ota_on_step(self)` → `ota_on_step(self, uint32_t elapsed_us)`。

- `elapsed_us` 是自上次调用经过的微秒数，由调用方提供真实时间；
- `app_timeout`、`transfer_timeout` 配置单位由「调度 tick 数」改为「微秒」；
- 运行时 `timeout_count`、`transfer_timeout` 语义由「剩余 tick 计数」改为
  「剩余微秒」，每次 `ota_on_step()` 按 `elapsed_us` 递减，减到 0 触发；
- 当时 `app_timeout == 0` 保持「下一次 `ota_on_step()` 立即跳转」；该历史
  行为已由下述 2026-09-15 契约修复替代；
- `transfer_timeout == 0` 保持「禁用传输空闲超时」。

SIL 全量回归 `17/17 PASS`（MinGW GCC 8.1.0，`-std=c11 -Wall -Wextra -Werror`）。

## 零步进契约修复（2026-09-15）

本次属于有状态单模块的时间与回调契约变更，已按用户要求解锁原实现基准。
仅修改 `ota_on_step()` 的零步行为和配套文档、SIL，不改变签名、字段布局、
Flash/摘要路径和所有权规则。NULL 返回 `EINVAL`、未初始化返回 `ENODEV`
的检查仍先于零步返回。

| 项目 | 原行为 | 当前契约 |
|---|---|---|
| `WAIT` 且 `app_timeout == 0` 的零步 | 立即调用跳转回调 | 返回 0，状态、计时与回调不变 |
| `app_timeout == 0` 的正步 | 尝试跳转 | 保持：首次正步仅尝试一次，回调返回后 `ENTER` 不自动重试 |
| 正 APP 超时 | 累计达到边界后跳转 | 保持：零步不消耗等待，精确到期或超大步长只触发一次 |
| `PREPARE/BURN` | 消耗传输超时 | 保持：零步不消耗；0 配置禁用，正超时精确到期清理 |
| `ENTER/CHECK` | 无时间动作 | 保持：零步和正步均不推进状态 |

调用方迁移：不能再用 `ota_on_step(self, 0)` 触发零超时跳转；应持续传入
真实经过的微秒数，在首次正步触发。应用/Loader 的调用方应保持实际时间源，
不以硬编码 1 微秒替代真实零增量。

新增 `wait_elapsed_boundaries`、`transfer_elapsed_boundaries`，并扩展
`complete_update_flow`。回归覆盖 `app_timeout` 为 0、1、2、`UINT32_MAX`，
传输超时为 0、2、`UINT32_MAX`；验证连续 64 次零步不改变完整实例或调用
Flash/跳转回调、到期前 1 微秒、精确到期、最大步长、传输进度保留和超时
清理、后续重启、一次性跳转与显式重新进入 `WAIT`。

本次实际验证：

| 检查 | 命令或配置 | 结果 |
|---|---|---|
| 宿主完整 SIL | `SIL/build_and_test.ps1`；MSYS2 UCRT64 GCC 16.1.0，`-std=c11 -Wall -Wextra -Werror -DOTA_ASSERT_MODE=1` | **19/19 PASS** |
| 反向回归 | 新 `test_main.c` 链接 `git show HEAD:ota/ota.c` 的修改前实现 | `wait_elapsed_boundaries` 在零超时零步处 FAIL；18/19，证明用例可捕获旧行为 |
| 宿主 assert 配置 | `OTA_ASSERT_MODE=0/1/2`，严格告警编译 `ota.c` | 全 PASS |
| Arm assert 配置 | Arm GNU Toolchain 15.2.1，三种 assert 模式，`-std=c11 -Wall -Wextra -Werror` | 全 PASS |
| 公共头独立包含 | GCC 与 Arm 分别独立编译 `ota_config.h`、`ota_define.h`、`ota.h` | 全 PASS |
| 未定义行为检查 | GCC `-fsanitize=undefined -fsanitize-undefined-trap-on-error`，无需 `libubsan` | **19/19 PASS**，未触发 trap |
| 差异与文档 | `git diff --check`；核对源文件、公共注释、配置字段和中文时序说明 | PASS |

本次未执行真实目标跳转与 Flash 验证。ASan 仍缺少本环境所需运行库，未验证；
上述 UBSan 使用 trap 模式，仅改变历史报告中“所有 UBSan 均不可运行”的限制。
未新增生产辅助函数；唯一实现增量是入口零步 guard，保留原单次跳转和减法
倒计时路径。临时反向回归对象与可执行文件已清理，未提交或推送。

补充 HPM6E80 目标编译：按项目实际 SEGGER 8.30 自带 RISC-V GCC 14.3.0
与汇编器参数，`ota.c`、`md5.c` 均在严格 C11、`-Wall -Wextra -Werror` 下
生成 `elf32-littleriscv` 对象。使用项目原有 RTL/errno 头环境，无临时错误号
定义。当前 App/Loader Release 构建成功，但工程排除了 OTA，因此仍未验证
目标调用链、Flash 操作和实际跳转。
