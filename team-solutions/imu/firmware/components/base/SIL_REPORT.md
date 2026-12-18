# Base 软件在环测试与合规审查报告

审查日期：2026-07-13
架构模式：无状态工具/算法
状态：**PASS - 14/14 项 SIL 测试通过**
版本状态：**已锁定**

## 审查范围

本次审查覆盖 `base.h`、`base.md`、`SIL/test_main.c` 和
`SIL/build_and_test.ps1`。重点检查 C11 宏行为、字节序转换、有效字段范围、
packed 结构体成员及低地址字节优先且字节内 MSB 优先的位域约定。

## 修复结果

| 编号 | 原状态 | 修复与证据 | 当前状态 |
|---|---|---|---|
| BASE-OPT-001 | field 宏被改为多层 inline/64 位通用实现 | `U8/U16/U32/U64_GET_FIELD` 和 `SET_FIELD` 按各自自然宽度直接实现 | 符合 |
| BASE-OPT-002 | `-O0` 下 inline helper 形成真实调用、栈帧和 `memcpy` 依赖 | 目标编译产物不再包含新增的 field helper 调用链 | 符合 |
| BASE-CONTRACT-001 | 测试和文档覆盖内部违约调用 | 只验证有效类型、有效宽度和稳定宏参数；错误类型、宽度及副作用参数归调用方契约 | 符合 |
| BASE-WIRE-001 | 外部协议输入可能产生非法 field 参数 | 协议组件必须先验证线缆长度和值域，再以有效参数调用 `base` 宏 | 由协议入口负责 |
| BASE-ABS-001 | 缺少绝对值宏 | 新增 `BASE_ABS` 和条件定义的 `ABS` 别名，不引入函数调用 | 符合 |
| BASE-UB-001 | 16 位字节交换 fallback 在部分整数提升模型上可能发生有符号左移溢出 | 左移前使用 `0x00FFU` 无符号掩码，将全部中间结果限制在 16 位无符号可表示范围 | 符合 |

## 测试证据

- 对全部 `uint8_t` 输入值、全部有效偏移、有效宽度和全部 `uint8_t`
  替换值进行穷举，验证提取和设置结果。
- 覆盖 16/32/64 位字段的跨字节和整宽边界。
- 覆盖字节序往返和独立字节交换向量。
- 穷举 `0x0000..0xFFFF`，分别验证 16 位直接 fallback 和公开字节交换宏。
- 覆盖 packed 结构体中的 16/32/64 位成员，并验证相邻字节不变。
- 穷举 `-32767..32767`，并覆盖 32/64 位最大可表示绝对值；明确排除有符号最小值。
- `BASE_MIN`、`BASE_MAX` 和 field 宏仅使用契约允许的稳定参数。
- `BASE_ABS`、`BASE_MIN`、`BASE_MAX` 和 field 宏均不接受带副作用参数。

## 构建与可移植性

| 检查 | 结果 |
|---|---|
| GCC 14.2.0，`-std=c11 -Wall -Wextra -Werror` | PASS |
| GCC 14.2.0，`-O2 -fstrict-aliasing -Wstrict-aliasing=2 -Wshift-overflow=2` | PASS |
| Arm GNU Toolchain 15.2.1，`-std=c11 -Wall -Wextra -Werror` | PASS |
| Arm GNU Toolchain 15.2.1，Cortex-M4 大端编译分支 | PASS |
| Cortex-M4 `-O2` `BASE_ABS(int32_t)` | `CMP + IT + NEG`，无调用、无栈帧 |
| Cortex-M4 `-O2` `BASE_ABS(int64_t)` | 内联比较和取负，无 helper、无栈帧 |
| Cortex-M4 `-O2` `base_bswap16` fallback | `REV16 + UXTH`，无 helper、无栈帧、无条件分支 |
| 公共头独立包含检查（与 Modbus/OTA 合计 13 个头） | GCC PASS，Arm PASS |
| `git diff --check` | PASS |
| 源码/测试/脚本注释语言扫描 | PASS，注释统一为简体中文 |

## 文档审查

`base.h` 保留字节交换 fallback 的公开函数文档，位域宏的字节和位编号约定已记录。
`base.md` 已集中记录 field、`BASE_ABS`、稳定参数、数值 ID 字节序和调用方责任。

## 版本锁定

当前 `base` 在声明的有效调用范围内未发现功能性问题，SIL、严格 host/Arm
编译和 Cortex-M4 指令检查均通过。本版本锁定后不再增加防御性 helper、通用
64 位 field 层或内部误用检查。16 位 fallback 的整数提升 UB 已修复并完成全输入
穷举；本次验证完成后重新锁定，后续功能修改必须重新运行本报告中的全部验证。

## 未验证项与残余风险

- 当前 MinGW 工具链未安装 `libasan`/`libubsan`，链接报错
  `cannot find -lasan` 和 `cannot find -lubsan`，因此 sanitizer 运行状态为
  **未验证**，不能据此声称运行时未定义行为已由 sanitizer 排除。
- 主机和 Arm 验证环境均为小端；大端分支通过编译和对称转换设计审查，
  但未在真实大端目标执行，状态为 **未验证**。
- 8 位有效输入域已穷举；16/32/64 位的全部数值组合不可实际穷举，使用
  全部字段形状、边界值和性质验证代替。该限制不得解释为全输入空间的形式化
  证明。
