# Modbus 公共节点与异常映射接口

## 适用范围

本文描述 `modbus.h`、`modbus_define.h` 和 `modbus.c` 提供的公共节点层。该层不解析 RTU 或 TCP 字节流，而是维护从站根节点、静态/动态子节点和统一的 `on_read/on_write` 业务回调。RTU/TCP 从站对象都内嵌一个根节点并包装本文接口。

编译 `modbus.c` 时需要 `modbus_define.h`、`modbus_config.h` 和 `Components/base` 的 `base.h`。如果只使用节点注册表，也可以不编译任何传输层源文件。

## 公共类型

`modbus_slave_t` 和 `modbus_slave_root_t` 是长期存在的可变实例句柄，分别指向 `struct modbus_slave` 和 `struct modbus_slave_root`。应用声明对象时使用结构体本体，再把地址传给 API。

`struct modbus_message` 是同步回调消息：

| 字段 | 含义 |
|---|---|
| `id` | 当前 Slave ID 或 Unit ID |
| `addr` | 当前标量操作的起始地址 |
| `data` | 读回调写入的值，或写回调读取的值 |
| `cmd` | `modbus_cmd_t` 功能码枚举 |
| `request_addr` | 本次请求的起始地址 |
| `request_len` | 本次请求的元素总数 |

`on_read(struct modbus_message *)` 返回 0 或 `modbus_exception_t` 异常码，可以写入 `data`；`on_write(const struct modbus_message *)` 返回 0 或 `modbus_exception_t` 异常码，只能读取消息。两个回调都在协议解析调用栈内同步执行，消息地址只在回调返回前有效。回调通过 `request_addr` 和 `request_len` 可获取完整请求上下文，批量操作时判断当前位置。

## 接口清单

| 接口 | 用途 | 关键返回值 |
|---|---|---|
| `modbus_slave_root_init` | 初始化调用方拥有的 root | `EINVAL`：root 为空 |
| `modbus_slave_root_create` | 分配并初始化 root | `NULL`：分配或初始化失败 |
| `modbus_slave_root_stop` | 释放动态子节点并解绑静态子节点 | `EINVAL`：root 为空 |
| `modbus_slave_root_delete` | 释放动态 root | `EINVAL`：句柄地址或句柄为空 |
| `modbus_slave_node_init` | 初始化未链接的静态节点 | `EINVAL`：node 为空 |
| `modbus_slave_node_create` | 创建并追加动态节点 | `NULL`：重复静态 ID、无效输入或分配失败 |
| `modbus_slave_add_node` | 追加调用方拥有的节点 | `EEXIST`：ID 或 owner 冲突 |
| `modbus_slave_remove_node` | 解绑但不释放节点 | 缺少 ID 也返回 0 |
| `modbus_slave_delete_node` | 解绑并释放动态节点 | `EPERM`：匹配节点是静态存储 |
| `modbus_slave_find_node` | 按 ID 查找节点 | 未找到返回 `NULL` |
| `modbus_exception_to_errno` | 将线上的异常字节映射为 errno | 保留异常返回 `EINVAL` |
| `modbus_coil_padding_is_zero` | 检查线圈最后字节的未用高位 | 不满足返回 `false` |

## 静态节点生命周期

```c
struct modbus_slave_root root;
struct modbus_slave node;

modbus_slave_root_init(&root, root_read, root_write);
modbus_slave_node_init(&node, 1U, register_read, register_write);
modbus_slave_add_node(&root, &node);

modbus_slave_remove_node(&root, 1U);
modbus_slave_root_stop(&root);
```

`modbus_slave_node_init` 应用于当前没有 `owner` 和 `next` 链接的节点。`add_node` 成功后 root 借用该节点存储，但不拥有其释放责任；使用静态节点的应用必须在 `remove_node` 或 `root_stop` 后才可复用或销毁它。

root ID 为 0，由 `modbus_slave_root_init` 自动建立。公共层不限制 ID 范围；RTU 包装层额外拒绝大于 247 的 ID，TCP 包装层允许完整 `uint8_t` Unit ID。

## 动态节点生命周期

```c
modbus_slave_root_t root = modbus_slave_root_create(NULL, NULL);
modbus_slave_t node = modbus_slave_node_create(root, 1U, register_read, register_write);

modbus_slave_delete_node(root, 1U);
modbus_slave_root_delete(&root);
```

动态节点由匹配的 root 拥有。相同 ID 已是 root 或动态节点时，`modbus_slave_node_create` 更新该节点回调并返回原节点；相同 ID 已是静态子节点时返回 `NULL`。`remove_node` 不会释放动态节点，调用方必须自行决定如何处理被解绑的动态节点；通常应直接使用 `delete_node`。

`modbus_slave_root_init` 不会扫描旧内存并释放动态子节点。对已经注册节点的 root 重初始化前，必须先显式调用 `modbus_slave_root_stop`，并且整个操作期间不得有并发或回调重入。

## 回调和异常

`NULL` 回调表示该节点不提供对应服务。协议层在单播请求中发现缺少服务时返回异常 `01`；RTU 广播没有响应。多元素功能码由传输层完成完整校验后逐元素调用公共回调，公共节点层不提供批量或回滚能力。

`on_read` 和 `on_write` 直接返回 `modbus_exception_t`（0 = 成功，1-11 = 标准异常码），无需通过 errno 中转。`modbus_exception_to_errno` 仅用于主站侧将线缆上的异常字节转为 errno，供 `on_completion` 使用。

## 约束

- 节点、消息和回调指针均由调用方提供；公共层不复制业务上下文。
- 同一静态节点不能同时属于多个 root。
- 从站回调期间禁止对所属传输实例执行 receive、stop、init、delete 或注册表修改。
- `delete_node` 只释放 `create` 创建的动态节点；栈或静态节点必须使用 `remove_node`。
- 两个 root 或两个传输实例之间没有共享可变节点状态，但如果业务回调访问同一寄存器存储，跨实例同步由应用负责。
