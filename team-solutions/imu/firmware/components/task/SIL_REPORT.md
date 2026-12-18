# task SIL 人工审核报告

审核日期：2026-09-09

状态：**PASS - 默认配置 13/13、once+cycle 配置 16/16、仅 once 配置 8/8、全关闭配置 5/5、256 槽配置 16/16 项测试通过**。

## 本次改造

`task` 组件由「生产者/消费者 + 抽象 tick」模型重构为「单上下文 `on_step` 推进」模型：

- 删除 `task_on_timer()` 与 `task_on_loop()`，合并为 `task_on_step(self, elapsed_us)`；
- 周期任务周期由抽象 tick 改为微秒，`cycle_us == 0` 表示每次 step 都执行；
- `task_delay()` 参数改为微秒；
- 回调签名由 `void (*)(void)` 改为 `void (*)(uint32_t elapsed_us)`，参数为距上次
  执行实际经过的微秒数；一次性任务取自单调时间基 `total_us` 的无符号差值，
  周期任务由本槽倒计时推算（`cycle - count + elapsed_us`）；
- 周期槽不再保存 `last_us`，也不再做取模重锚：倒计时自完整周期递减，
  触发后从完整周期重新开始，边界随主循环抖动自然漂移；
- 移除 `_Atomic tick_total` / `tick_consumed`，仅一次性任务的
  `registered`/`pending` 保留原子（`task_once_trigger` 仍支持多生产者）；
- 一次性任务空槽快路径改用「原子 load 快速跳过 + exchange 取出」，避免每个
  step 对全部空槽做原子 RMW。

## 审核文件范围

- 生产代码：`task.c`、`task.h`、`task_define.h`、`task_config.h`、`task.md`
- SIL：`SIL/test_main.c`、`SIL/compat.h`、`SIL/build_and_test.ps1`

## SIL 覆盖范围

测试套件覆盖任意旧字节首次初始化、静止期重复初始化、初始回调后完整周期及
`9/10` us 精确边界、`cycle_us == 0` 每次执行、超大 `elapsed_us` 合并、周期/
一次性槽位容量加一、延时/上下文时序、时间基 `2^32` 回绕、回调计时参数、
未注册触发、pending 全部布尔状态、NULL/错误路径、双实例隔离、十亿次确定性
`on_step` 更新、四个 pthread 生产者并发触发，以及默认、once+cycle、仅 once、
全关闭和 256 槽五种运行配置。回调内对同一实例执行初始化、删除或 step 重入
违反调用方契约，不作为 SIL 支持场景。

## 结果与复现方法

编译器为 MSYS2 clang64（`C:/msys64/clang64/bin/clang.exe`，clang 22.1.8）。
此前使用的 MWORKS GCC 15.2 已从本机移除，故改用 clang64/clang 承担构建。

```bash
clang -std=c11 -Wall -Wextra -Werror -g -O0 -pthread \
  -DTASK_ASSERT_MODE=1 -DTASK_SIL_ALLOC_HOOK=1 -Dmalloc=task_test_malloc \
  -I ../../base -I .. -I . -include compat.h \
  -o test_task.exe test_main.c ../task.c
```

结果：默认配置 `13/13`；`ONCE_TASK_MAX_NUM=2`、默认 cycle 配置 `16/16`；
`ONCE_TASK_MAX_NUM=2`、`CYCLE_TASK_MAX_NUM=0` 配置 `8/8`；两个上限均为 0 的
配置 `5/5`；两个上限均为 256 的配置 `16/16`。断言关闭时，全关闭和仅 once 两种
生产代码配置通过 `-Werror` 严格编译。确定性压力测试种子为 `2052854324`。

## 已修复问题

| ID | 优先级 | 分类 | 证据与影响 |
|---|---:|---|---|
| TASK-P2-003 | P2 | 已修复 | 槽遍历使用 `uint8_t`，配置 256 时严格构建失败且非严格构建会回绕。全部索引改为 `uint32_t`，256 个 once/cycle 槽均逐一注册并验证容量加一返回 `ENOSPC`。 |
| TASK-P2-004 | P2 | 已修复 | 初始周期回调曾把触发该回调的同一批 tick 再次从新周期中扣除。初始分支现直接装载完整周期；`cycle_periodic` 验证 cycle=10 us 时第 9 us 不触发、第 10 us 精确触发。 |
| TASK-P2-005 | P2 | 已修复 | 两类任务全关闭或仅 once 且 `TASK_ASSERT_MODE=NONE` 时，严格构建因参数只在断言中使用而失败。关闭分支现显式处理参数。 |
| TASK-P2-001 | P2 | 已修复 | `task_config.h` 缺少 Section 3（编译期范围及组合条件校验）。现已补全 Section 3 及注释。 |

## 尚未验证

| ID | 优先级 | 分类 | 证据与影响 |
|---|---:|---|---|
| TASK-UV-001 | P2 | 目标平台属性未验证 | 主机语法编译无法证明原子操作在所有目标平台上链接时不依赖辅助锁，也无法证明其满足 ISR 延迟约束。应针对每一种 MCU/工具链组合运行目标平台链接及运行时冒烟测试。 |

未复现增量丢失、时间基溢出、余量调度、一次性任务或实例隔离缺陷。

## 未穷举输入空间

`pending` 的 false/true 有限域已全部覆盖；全关闭、单特性、默认和 256 槽容量
边界均执行验证。`elapsed_us` 是 32 位值，任意长度调用序列及线程交错的笛卡尔积
不可穷举。SIL 覆盖零值、初始回调后的 `9/10` 精确到期边界、`UINT32_MAX` 邻域、
模 2^32 回绕、十亿次固定种子序列和四生产者真实并发；这属于逐维边界、并发交互
和确定性属性证据，不宣称枚举全部调用序列。

## 验证矩阵

| 检查项 | 结果 |
|---|---|
| C11 主机编译（clang 22.1.8），`-Wall -Wextra -Werror`，五种配置 | PASS |
| `TASK_ASSERT_MODE=NONE`，仅 once 与全关闭生产配置 | PASS（严格编译） |
| 公共头文件可独立包含 | PASS (`3/3`) |
| ASan/UBSan | 未运行；已配置的 clang64 工具链中未单独配置 sanitizer 运行库 |
