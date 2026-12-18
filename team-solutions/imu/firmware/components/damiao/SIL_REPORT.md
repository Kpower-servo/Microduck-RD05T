# damiao SIL 审查报告

审查日期：2026-08-02

状态：**PASS - 17/17 项测试通过**（含 10 亿次随机 CAN 帧应力测试）。

## 审查文件

- 生产代码：`damiao.c`、`damiao.h`、`damiao_define.h`、`damiao_config.h`、`damiao.md`
- SIL：`SIL/test_main.c`、`SIL/compat.h`、`SIL/build_and_test.ps1`

## SIL 覆盖范围

测试套件覆盖初始化和空参数、静止状态下使用两份外部配置连续初始化、无效数值范围、NaN/Inf 命令、精确 CAN 封装格式、特殊命令前缀、MIT 命令黄金向量、浮点命令及显式反馈黄金向量、回调内合法同步接收重入与 `damiao_echo()`、启用/禁用、双实例隔离、随机化 CAN 输入，以及全部 2048 个标准 CAN ID 与 256 个 DLC 值的笛卡尔积。配置 ID 的完整 0..255 输入域、IDE 和 RTR 元数据也分别逐值穷举。随机测试会输出其固定种子；审查所用运行的种子为 `3558476894`。

新增回归测试重点覆盖精确报文字节、非有限值输入拒绝、实例隔离，以及格式错误流量之后的恢复。MIT、特殊命令、浮点位置/速度和反馈黄金向量同时验证内部 packed 视图改造没有改变线缆字节。反馈测试还验证接收路径不再隐式发送、缺少 `on_send` 时返回 `ENODEV`，以及 `on_command` 内同步调用 `damiao_echo()`。

## 结果与复现方法

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File '.\SIL\build_and_test.ps1'
```

结果：`17/17 passed`（含 10 亿次随机 CAN 帧应力测试，seed=3558476894，耗时约 22s），退出码为 `0`。

## 已修复问题

| ID | 优先级 | 分类 | 证据与影响 |
|---|---:|---|---|
| DAMIAO-P3-001 | P3 | 已修复 | 帧、命令、反馈和配置均改为显式 `struct` 值类型；只有可变实例保留 `damiao_t` 句柄。API 和回调使用真实的指向对象常量性。 |
| DAMIAO-P3-002 | P3 | 已修复 | 11 位 CAN ID 的 mode/node 提取统一使用 `BASE_GET_FIELD`，并在局部宏注释中记录 `mode[10:8], node[7:0]` 布局。 |
| DAMIAO-P3-003 | P3 | 已修改 | 删除 `on_feedback` 提供者回调和接收后的隐式反馈路径；`damiao_echo(self, feedback)` 现在是唯一反馈组帧与发送入口，缺少 `on_send` 时返回 `ENODEV`。 |
| DAMIAO-P3-004 | P3 | 已修复 | 所有回调现在接收来源 `self`；帧和命令指针为只读且只在同步回调期间有效。多实例可以使用同一回调实现可靠路由，`on_command` 可同步调用 `damiao_echo()`。 |
| DAMIAO-P1-005 | P1 | 契约澄清 | `damiao_init` 的 `config` 是独立调用方对象，不得位于 `self` 内部。实现不读取 `self` 的旧内容，也不复制整份配置到栈；两份外部配置连续初始化会清除旧状态并建立完整可用的新对象。 |
| DAMIAO-P3-006 | P3 | 已简化 | 删除仅用于回调内生命周期变更的代际字段、比较和取消分支。生命周期操作要求实例静止；合法的同实例 `damiao_on_recv()` 同步重入由 `callback_receive_reentry` 验证，内外两层接收均正常完成且不会隐式发送反馈。 |
| DAMIAO-P2-007 | P2 | 已修复 | 配置 ID 明确限制为反馈帧可无损表达的 0..15；测试穷举全部 256 个 `uint8_t` 值，非法值返回 `EINVAL` 且不修改活动对象。 |
| DAMIAO-P2-008 | P2 | 已修复 | 固定 CAN 载荷改为内部 `#pragma pack(push, 1)` 视图；公开 payload 缓冲区显式对齐，精确 DLC 校验先于直接视图访问，不创建 RX/TX 载荷副本。MIT/反馈部分宽度字段使用原始同宽 `base.h` 宏，完整浮点字段显式执行 little-endian 转换；尺寸和关键偏移均由 `_Static_assert` 固定。纯字段读取包装函数已删除。 |
| DAMIAO-P3-009 | P3 | 已修复 | `_damiao_temperature_to_u8` 为 2 行有效代码的短函数，仅 2 个生产调用点，不满足 Short Function Reuse Gate（≥3 个独立生产调用点）。已删除该函数，在 `damiao_echo` 的两个调用处直接内联 `_damiao_clamp` + 类型转换。 |
| DAMIAO-P3-010 | P3 | 已修复 | SIL `test_main.c` 全部 23 处函数文档注释使用 `/** @brief */` 格式，违反 `/// @brief` 要求。已统一转换为 `/// @brief` 行注释格式。 |
| DAMIAO-P2-011 | P2 | 已修复 | 随机 CAN 帧应力测试迭代次数为 100,000，未达到 AGENTS.md 规定的 CAN 协议应力测试最低 1,000,000,000 次迭代。已扩展为 10 亿次（seed=3558476894），实测耗时约 22 秒，测试正常通过且后续恢复帧正确派发。

上述项目均有现有或新增回归条件验证其公开契约。

## 未穷举输入空间

配置 ID、标准 CAN ID、DLC、IDE 和 RTR 的有限域已逐值穷举。8 字节载荷共有 2^64 种组合，无法全部枚举；载荷证据由独立黄金向量、全部特殊命令、非有限浮点、边界钳位、错误后恢复和 1,000,000,000 个固定种子随机帧组成，不宣称覆盖全部载荷排列。

## 验证矩阵

| 检查项 | 结果 |
|---|---|
| C11 主机编译，`-Wall -Wextra -Werror` | PASS |
| `DAMIAO_ASSERT_MODE_NONE` 主机严格编译 | PASS |
| 公共头文件可独立包含 | PASS (`3/3`) |
| 函数与回调文档契约检查 | PASS |
| GCC 14.2 `-fanalyzer` | PASS |
| ARM GCC 15.2 Cortex-M4，C11、`-Wall -Wextra -Werror` 目标对象严格编译 | PASS |
| ASan/UBSan | 未运行；配置的 MinGW 工具链不提供相应运行库 |

已实现 API 未涵盖的协议变体仍未经验证；本报告不对已测试 DaMiao 帧格式以外的内容作出符合性声明。

## 动态对象接口补充验证

新增 `damiao_create()` 和 `damiao_delete()`。`create` 通过普通 guard 在
`DAMIAO_ASSERT_MODE_NONE` 下安全拒绝 NULL 配置，并复用 `damiao_init()`；
`delete` 不增加 ownership/magic 状态，要求接收路径和同步回调已结束。
`dynamic_lifecycle` 已覆盖成功创建、NULL/非法配置失败、删除置空及 NULL 删除
错误。本次完整 DaMiao SIL 已重新构建并实际运行，结果为 `17/17 PASS`。
