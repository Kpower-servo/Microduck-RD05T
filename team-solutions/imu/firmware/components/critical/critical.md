# critical 组件

## 用途

`critical` 使用 ARM PRIMASK 提供全局中断启用/禁用临界区。它可在不同 Cortex-M 架构之间移植；在非 ARM 平台上退化为空操作。

## 公共 API

| API | 用途 | 返回值 |
|---|---|---|
| `critical_enter()` | 禁用中断并返回先前的 PRIMASK 状态 | `uint32_t`（先前的 PRIMASK） |
| `critical_exit(primask)` | 恢复由 `critical_enter()` 捕获的 PRIMASK 状态 | `void` |

## 使用方式

```c
uint32_t primask = critical_enter();
// ... critical section ...
critical_exit(primask);
```

## 注意事项

- `critical_enter()` / `critical_exit()` 是可选的平台适配器，应用可在调用便携组件的边界处使用；`task`、`ringbuffer` 等便携组件不直接依赖它。
- 在非 ARM 平台上，两个函数均为空操作。
- 支持的架构：ARMv6-M、ARMv7-M、ARMv7E-M、ARMv8-M。
