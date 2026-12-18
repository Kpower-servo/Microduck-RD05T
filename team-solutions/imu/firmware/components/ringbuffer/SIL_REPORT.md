# ringbuffer SIL 人工审核报告

审核日期：2026-08-02

状态：**PASS - 21/21 项测试通过**。

## 审核文件范围

- 生产代码：`ringbuffer.c`、`ringbuffer.h`、`ringbuffer_define.h`、`ringbuffer_config.h`、`ringbuffer.md`
- SIL：`SIL/test_main.c`、`SIL/compat.h`、`SIL/build_and_test.ps1`

## 编译期结构布局保护

`ringbuffer_define.h` 在 `struct ringbuffer` 定义后新增 4 条 `_Static_assert`：
1. `sizeof(_Atomic uint32_t) == sizeof(uint32_t)` — 确保原子宽度与普通 uint32_t 一致，是无锁操作的基础。
2. `_Alignof(_Atomic uint32_t) >= _Alignof(uint32_t)` — 确保原子类型对齐不低于普通类型。
3. `offsetof(read_state) % sizeof(uint32_t) == 0` — `read_state` 自然对齐，保证原子 load/store 正确。
4. `offsetof(write_state) % sizeof(uint32_t) == 0` — `write_state` 同上。

若任一断言在目标工具链上触发编译错误，表明该平台无法以无锁方式操作 `_Atomic uint32_t`。

## SIL 覆盖范围

测试套件覆盖初始化、原子无锁性主机验证、实际采用的 4 字节粒度容量规范化、请求容量 0..256 和每个有效读写长度的穷举矩阵、单字节/批量/部分读写、满/空/复位/回绕状态、DMA 指针宽度与范围验证、DMA 满后溢出与 reset 恢复、零长度边界、全部 API 入口 NULL 指针断言、双实例隔离、快速复位 1000 次循环重用（鲁棒性 — 快速状态变更）、一百万次随机操作，以及 200000 字节真实 pthread SPSC 顺序传输。

新增回归测试固定了当前的 `6 -> 4` 规范化行为，验证 64 位主机 DMA 地址不会发生指针截断，并确认各对象相互独立。

2026-08-02 新增 5 项补强测试 (21/21)：
- `null_error`：覆盖全部公开 API 入口的 NULL `self`/`data`/`buffer` 断言返回（`EINVAL` 或 `0U`），补全 ERROR 返回路径覆盖。
- `zero_boundary`：验证 `put`/`get` 零长度调用返回 0 且不影响队列状态。
- `reset_boundary`：1000 次快速 `putchar`-`reset`-`putchar`-`getchar` 循环，验证快速状态切换后队列保持一致性（鲁棒性 — 快速状态变更）。
- `dma_error`：DMA 分两步填满 + 溢出拒收 (`ENOSPC`) + `reset` 后正常 `putchar`/`getchar` 恢复，验证 DMA 路径错误后可安全回退到普通读写。

同步进行代码规范化：
- `ringbuffer.c` 内部函数 `_ringbuffer_space_len` 注释由 `/** @brief */` 改为 `/// @brief`（AGENTS.md 第 146 行）。
- `SIL/test_main.c` 全部 20 个测试函数补全 `/// @brief` Doxygen 注释，旧有 `/** @brief */` 统一转为 `///` 格式。
- `SIL/build_and_test.ps1` 增加 MWORKS 内嵌 GCC 15.2 自动回退路径。

## 结果与复现方法

```powershell
# 方式一：gcc 已在 PATH 中
powershell -NoProfile -ExecutionPolicy Bypass -File '.\SIL\build_and_test.ps1'

# 方式二：指定 MWORKS 内嵌 GCC
powershell -NoProfile -ExecutionPolicy Bypass -File '.\SIL\build_and_test.ps1'
```

结果：`21/21 passed`，退出码为 `0`。压力测试固定种子为 `0x52494E47`
（十进制 `1380535879`），每次运行均可复现相同操作序列。

## 已修复问题

| ID | 优先级 | 分类 | 证据与影响 |
|---|---:|---|---|
| RINGBUFFER-P2-001 | P2 | 已修复 | `ringbuffer.h` 已与实现和 `ringbuffer.md` 统一，明确容量向下规范化为 4 字节倍数且结果至少为 4；`exhaustive_length_matrix` 穷举请求容量 0..256。 |
| RINGBUFFER-P3-001 | P3 | 已修复 | `_ringbuffer_status` 和 `_ringbuffer_space_len` 均只保留首次声明处的一份私有 Doxygen 注释。 |
| RINGBUFFER-P2-002 | P2 | 已修复 | 旧长度路径先分类再反序重读状态，消费者恰好排空时可把空队列误算为满并虚假返回 `ENOSPC`。当前实现在写状态读取前后核对读状态稳定，再用同一组快照计算；`spsc_concurrency` 覆盖真实生产者/消费者回绕和顺序完整性。 |

## 尚未验证

| ID | 优先级 | 分类 | 证据与影响 |
|---|---:|---|---|
| RINGBUFFER-UV-001 | P2 | 目标平台属性未验证 | C11 原子操作可针对 Cortex-M4 编译。**主机侧已缓解**：`_Static_assert` 确保原子字段自然对齐（`ringbuffer_define.h`），`atomic_lock_free` SIL 测试验证 x86_64 GCC 15.2 主机上 `atomic_is_lock_free` 为真。目标 MCU（Cortex-M4）上仍需在每种受支持的 MCU 工具链上确认 `atomic_is_lock_free` 结果及链接符号。 |

未复现指针截断、回绕、容量或实例隔离方面的运行时缺陷。

## 未穷举输入空间

SIL 穷举请求容量 0..256 及每个规范化容量内的全部读写长度，并覆盖无效大尺寸边界、DMA 地址边界、一百万次顺序状态操作和 200000 字节真实 SPSC。`uint32_t` 全尺寸域和任意线程调度序列不可在有限测试中全部枚举；其余空间按零/小于最小值/有效规范化区间/打包索引上限及以上进行等价类覆盖。

## 验证矩阵

| 检查项 | 结果 |
|---|---|
| C11 主机编译，`-Wall -Wextra -Werror`，`RINGBUFFER_ASSERT_MODE=1` | PASS |
| 公共头文件可独立包含 | PASS (`3/3`) |
| GCC 14.2 `-fanalyzer` | PASS |
| ARM GCC 15.2 Cortex-M4 语法编译 | PASS（仅语法检查） |
| ASan/UBSan | 未运行；已配置的 MinGW 工具链中不提供 sanitizer 运行库 |

## 动态对象接口补充验证

新增 `ringbuffer_create()` 和 `ringbuffer_delete()`。`create` 在分配前使用普通
指针检查，因此 `RINGBUFFER_ASSERT_MODE_NONE` 下传入 `NULL` 后备区仍返回
`NULL`。`create_delete` 覆盖创建成功、初始化失败、删除置空、两类 NULL
删除错误及借用后备区不释放。本次主机 SIL 实际结果为 `21/21 PASS`。

## 2026-08-02 变更记录

### 新增 SIL 测试（5 项）

| 测试 | 类别 | 覆盖 |
|------|------|------|
| `null_error` | 错误路径 | `init`/`create`/`delete`/`reset`/`data_len`/`putchar`/`getchar`/`put`/`get`/`dma_update` 全部公开 API NULL 指针断言 |
| `zero_boundary` | 边界 | `put`/`get` 长度 = 0 返回 0，队列不变 |
| `reset_boundary` | 鲁棒性 — 快速状态变更 | 1000 次 put-reset-put-get 循环，验证 reset 后完全清空 |
| `dma_error` | 鲁棒性 — DMA 恢复 | DMA 分步填满 → 溢出 ENOSPC → reset → normal put/get 恢复 |
| `init_atomic` | 原子性验证 | 主机 `atomic_is_lock_free` 运行时检查，缓解 RINGBUFFER-UV-001 主机侧 |

### 测试命名规范化

全部 16 个非标准测试名对齐 AGENTS.md《测试命名约定》模式：

| 旧名称 | 新名称 | 后缀 |
|--------|--------|------|
| `dynamic_lifecycle` | `create_delete` | — |
| `size_round_down_behavior` | `init_size_boundary` | `_boundary` |
| `exhaustive_length_matrix` | `init_matrix` | — |
| `multiple_instances` | `isolation` | — |
| `fill_empty` | `fill_boundary` | `_boundary` |
| `wraparound` | `wraparound_boundary` | `_boundary` |
| `stress` | `stress_sequential` | `_stress` |
| `partial_read` | `read_boundary` | `_boundary` |
| `partial_write` | `write_boundary` | `_boundary` |
| `dma_address_width` | `dma_boundary` | `_boundary` |
| `spsc_concurrency` | `integration_spsc` | `_integration` |
| `null_pointer_assertions` | `null_error` | `_error` |
| `zero_length` | `zero_boundary` | `_boundary` |
| `rapid_reset_reuse` | `reset_boundary` | `_boundary` |
| `dma_recovery` | `dma_error` | `_error` |
| `atomic_lock_free` | `init_atomic` | — |

### 代码规范化

| 文件 | 变更 | 规则引用 |
|------|------|----------|
| `ringbuffer.c:16` | `_ringbuffer_space_len` 注释 `/** @brief */` → `/// @brief` | AGENTS.md 第 146 行 |
| `SIL/test_main.c` | 全部 20 个函数补全 `/// @brief` Doxygen 注释，旧有 `/** @brief */` 统一转 `///` | AGENTS.md 第 139 行 |
| `SIL/build_and_test.ps1` | 增加 MWORKS 内嵌 GCC 15.2 自动回退路径 | — |
| `ringbuffer_define.h` | 新增 4 条 `_Static_assert` 保护原子字段对齐与宽度 | AGENTS.md《平台无关性》 |
