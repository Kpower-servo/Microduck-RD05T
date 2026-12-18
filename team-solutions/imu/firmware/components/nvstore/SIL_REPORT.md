# nvstore SIL 人工审核报告

审核日期：2026-07-13（补充修订：2026-08-02）

状态：**通过 - 13 项测试全部通过**。结论适用于 `nvstore.md` 声明的双存储区、内存映射、本机端序持久化契约。

## 审核范围

- 生产代码：`nvstore.c`、`nvstore.h`、`nvstore_define.h`、`nvstore_config.h`、`nvstore.md`
- SIL：`SIL/test_main.c`、`SIL/compat.h`、`SIL/build_and_test.ps1`
- 架构：有状态单模块；缓存、两个存储区和同步擦写回调均由调用方拥有，每个实例独立保存运行状态

## 已纠正问题

| ID |   原优先级 | 最终状态 | 纠正及回归证据 |
|---|---:|---|
| NVSTORE-P3-002 | P3 | 文档格式合规 (2026-08-02) | 全部私有函数注释由 `/** @brief */` 改为 `/// @brief`，补充完整 `@param`/`@return`。SIL 测试函数和辅助函数同步修正。 |
| NVSTORE-P3-003 | P3 | 三段式结构合规 (2026-08-02) | `nvstore_read` 和 `nvstore_write` 的 `NVSTORE_ASSERT` 移至局部变量声明之前，与 `nvstore_init` 结构一致。 |
| NVSTORE-P3-004 | P3 | 短函数重用门禁 (2026-08-02) | 内联 `_nvstore_bank_crc`（2 调用点、2 有效行）和 `_nvstore_index_after`（2 调用点、2 有效行）；两函数均不满足 3 个生产调用点要求。CRC 计算和序号比较逻辑直接展开在各自的调用点内。 |
| NVSTORE-P3-005 | P3 | 测试代码文档补充 (2026-08-02) | 测试辅助函数 `_test_crc16_update`、`_prepare_test_bank`、`_mock_erase`、`_mock_write` 添加完整 `@param`/`@return` 注释。 |---|
| NVSTORE-P1-001 | P1 | 符合已声明契约 | `nvstore_init()` 只校验独立外部配置，不读取旧 `self`；校验后清空对象再赋值配置。`invalid_reinit_preserves_instance` 验证无效配置不改变活动对象，`external_config_reinit` 验证两份外部配置连续初始化建立全新状态。 |
| NVSTORE-P1-002 | P1 | 复核为调用方违约 | Flash 回调内调用同实例 API 或执行生命周期变更不属于支持契约。组件已删除仅为该违约场景服务的额外运行状态和兼容分支；合规调用只保留真实 Flash 错误处理和尾部最后提交。 |
| NVSTORE-P3-001 | P3 | 符合仓库类型规则 | 删除配置值对象 `nvstore_config_t` 指针别名；API 使用 `const struct nvstore_config *`，仅可变实例保留 `nvstore_t` 句柄。 |

持久化尾部通过 `memcpy` 读入对齐的局部结构体后解析，不解引用任意地址上的多字节结构体。地址计算在访问前检查 `uintptr_t` 回绕和双存储区重叠；写入按载荷、有效尾部顺序提交，随后核对魔数、序号、CRC 和完整存储区有效性。

## 穷举与行为覆盖

| 范围 | 可执行证据 |
|---|---|
| 缓存尺寸 | 对 64 字节测试存储区遍历 `0..56` 全范围及上限加一 `57`；仅 `1..56` 有效。每个拒绝值后立即验证有效初始化恢复。 |
| 双实例矩阵 | 每个有效缓存尺寸均由两个独立实例写入不同字节模式，再按逆序读取并逐字节核对，证明配置、缓存和存储区隔离。 |
| 配置与地址 | 空指针、必需回调、零尺寸、载荷/尾部边界、相同地址、重叠区间和 `uintptr_t` 末端回绕。 |
| 持久化正确性 | 独立固定 CRC/尾部黄金向量、双存储区新旧选择、序号 `UINT32_MAX -> 0` 回绕、载荷损坏回退。 |
| 故障与恢复 | 擦除失败在载荷写入前停止；载荷写入失败不产生有效尾部，且两者均验证后续写入恢复；尾部写入失败保留上一有效存储区。 |

## 验证结果

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\nvstore\SIL\build_and_test.ps1
```

- GCC 14.2 C11，`-Wall -Wextra -Werror`：`13/13` 通过
- `NVSTORE_ASSERT_MODE=0/1/2` 严格语法编译：全部通过
- GCC 14.2 `-fanalyzer`：通过
- `nvstore_config.h`、`nvstore_define.h`、`nvstore.h` 独立包含：`3/3` 通过
- ARM `arm-none-eabi-gcc` Cortex-M4，C11、`-Wall -Wextra -Werror`：通过
- 文档门禁：全部函数（公开 API 及私有函数）均使用 `///` Doxygen 注释，含完整 `@brief`/`@param`/`@return`；公共 API 参数、错误、借用缓存寿命和回调同步性已核对

## 有意保留范围与未验证项

- 持久化载荷和尾部采用目标平台本机端序；跨端序迁移和载荷模式版本迁移由产品负责，当前模块不宣称支持。
- 闪存必须可直接读取，擦除粒度、写入对齐、掉电电气特性和磨损均由平台回调及产品存储布局保证。
- 未在真实闪存、掉电注入、ISR/任务并发和全寿命磨损条件下验证；并发访问仍要求调用方串行化。
- 当前 MinGW 环境未提供可用的 ASan/UBSan 运行时，不能据此宣称硬件持久化链路已完全验证。

## 动态对象接口补充验证

新增 `nvstore_create()` 和 `nvstore_delete()`。`create` 在调用统一
`nvstore_init()` 前用普通 guard 拒绝 NULL 配置，兼容
`NVSTORE_ASSERT_MODE_NONE`；对象不持有 cache、Flash 或回调资源的释放权。
`dynamic_lifecycle` 覆盖创建成功、NULL/无效配置失败、删除置空、NULL 删除
错误及借用资源删除后仍可访问。本次主机 SIL 实际结果为 `13/13 PASS`。
