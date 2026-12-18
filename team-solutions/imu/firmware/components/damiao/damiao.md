# damiao 组件

## 范围

`damiao` 提供达妙电机 CAN 协议解析、命令解码、反馈组帧和数值转换能力。组件不依赖具体的 CAN 外设、调度器或电机控制模型；应用通过 `struct damiao_config` 中的回调完成连接。

反馈帧使用 4 位字段承载电机 ID，因此支持范围为 `0..15`。初始化会拒绝更大的 ID，不会进行截断。

## 封装

- `damiao_config.h` 仅保存应用可调的编译期选项。
- `damiao_define.h` 保存统一断言宏、`error_t` 返回类型支持、协议常量、公共结构体、回调和对象类型。
- `damiao.h` 只公开业务 API。
- 命令字节、CAN DLC、ID 掩码和 MIT 增益上限等固定协议值不可配置。

## 线缆载荷

MIT、特殊命令、浮点位置/速度和反馈均使用 `damiao.c` 内部的 packed
结构体/union 视图。公开 `frame.data` 具有 32 位对齐；接收路径先检查精确
DLC，再把只读视图直接指向该缓冲区，不创建载荷副本，也不在同步调用结束后
保留视图。反馈直接在发送帧的 `frame.data` 上完成组帧。

MIT 和反馈中的部分宽度字段直接把原始线序、同宽的 `uint8_t`/`uint16_t`
成员交给 `base.h` 字段宏。浮点位置和速度以完整的 32 位 little-endian
成员承载，先显式转换为 CPU 字节序，再按 32 位浮点对象表示还原。每个固定
视图都使用编译期断言校验总尺寸和关键字段偏移。

## 公共 API

| API | 用途 | 返回值 |
|---|---|---|
| `damiao_init(self, config)` | 初始化协议对象 | `error_t` |
| `damiao_create(config)` | 动态分配并初始化协议对象 | 成功返回对象，失败返回 `NULL` |
| `damiao_delete(self)` | 释放动态对象并将句柄置为 `NULL` | `0`、`EINVAL` |
| `damiao_echo(self, feedback)` | 组装并发送一帧反馈 | `0`、`EINVAL`、`ENODEV` |
| `damiao_on_recv(self, frame)` | 向解析器输入一个标准 CAN 帧 | `error_t` |

`damiao_create()` 只分配 `struct damiao` 并复用 `damiao_init()`；只有该函数
返回的对象可以传给 `damiao_delete()`。删除前必须保证接收处理和所有同步
回调均已结束，并停止其他任务或 ISR 的访问。配置按值保存在对象内部，删除
不会释放任何应用回调目标。

## 回调

- 每个回调都接收来源 `self`，因此同一回调实现可以在不使用隐藏全局状态的情况下路由多个实例。
- `on_send`：由 `damiao_echo()` 同步调用，发送一个已组装的反馈 CAN 帧；帧为只读，只在同步回调期间有效。
- `on_reg`：处理目标为 `0x7FF` 的广播寄存器访问帧；帧为只读，只在本次调用期间有效。
- `on_special`：处理 `0xFC/0xFD/0xFE/0xFF` 特殊命令。
- `on_message`：接收解码后的只读 MIT、位置速度或速度命令；命令只在回调期间有效，回调可同步调用 `damiao_echo()` 发送应用提供的反馈。
- 接收路径不自动发送反馈。应用在需要回复时调用 `damiao_echo(self, feedback)`；该函数组帧后同步调用 `on_send`，缺少发送回调时返回 `ENODEV`。
- 对象不保存可变协议会话状态。回调可以在同一个已初始化实例上同步调用 `damiao_echo()` 或 `damiao_on_recv()`；每层接收使用独立的栈内命令对象，回调不得保留命令指针。`damiao_init()` 和 `damiao_delete()` 是顶层生命周期操作，只能在该实例没有活动 API、嵌套接收或回调时调用；在回调内重初始化或删除同一实例，以及并发访问同一实例，均属于调用方违约，不提供代际检测或取消分支。静止状态下使用独立外部配置重新初始化仍会清除旧内容并建立完整可用的新对象。

## 断言

统一使用 `DAMIAO_ASSERT(cond, err)`。`DAMIAO_ASSERT_MODE` 可选择返回、死循环或空操作模式。公共指针输入无效时使用 `EINVAL`。
