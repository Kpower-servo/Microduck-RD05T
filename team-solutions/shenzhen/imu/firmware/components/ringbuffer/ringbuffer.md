# ringbuffer 组件

## 适用范围

`ringbuffer` 是使用调用方固定存储区的字节队列，支持一个生产者和一个消费者。
调用方拥有 `struct ringbuffer` 和后备字节数组。初始化把请求容量向下对齐到
四字节倍数；结果必须至少为 4，且不能超过 `2^31` 字节。

## 并发契约

读位置和写位置分别保存在 C11 原子 32 位状态中：bit 31 是镜像位，bit 0..30
是索引。release 发布和 acquire 获取使单生产者/单消费者可以跨 ISR 与主循环
传递数据，不依赖平台临界区。

长度计算在读取写位置前后核对读位置保持不变，再用同一组快照计算结果。因此，
消费者恰好排空时不会把旧读位置和新读位置混合成虚假的满状态。

只能有一个上下文调用生产者接口（`putchar`、`put` 或 `dma_update`），
也只能有一个上下文调用消费者接口（`getchar` 或 `get`）。多生产者、
多消费者、使用期间 reset，或 DMA 发布与另一个生产者混用，都需要外部串行化。

## 普通读写

`ringbuffer_put()` 和 `ringbuffer_get()` 尽可能传输可写或可读的字节数，
返回实际长度。单字节接口在满时返回 `ENOSPC`，空时返回 `ENODEV`。
读写索引相等时，镜像位用于区分满与空。

## 环形 DMA 发布

```c
error_t ringbuffer_dma_update(ringbuffer_t self,
                              uintptr_t dma_addr,
                              uintptr_t last_dma_addr);
```

两个地址都必须位于后备区间内；恰好等于区间末端的地址会归一化为基地址，
表示硬件回绕。`last_dma_addr` 必须匹配当前已发布写索引，防止过期采样从错误
起点推进队列。

函数只在本次 DMA 进度不超过当前空闲空间时发布新写状态：

- 地址、算术范围或旧地址关联无效时返回 `EINVAL`；
- 进度会覆盖未读数据时返回 `ENOSPC`；
- 合法进度（包括未移动）返回 0。

当前地址和上次地址相同时，接口无法判断是否已经完整回绕一次或多次。调用方
必须在 DMA 走完整个缓冲区前采样并发布，并保证 DMA 写入对 CPU 可见。发生
实际 DMA 越界后，硬件可能已经覆盖未读字节，应停止并重置该数据流。

## API 返回值

| API | 返回值 |
|---|---|
| `ringbuffer_init` | `0`、`EINVAL` |
| `ringbuffer_create` | 成功时返回动态对象，分配或初始化失败时返回 `NULL` |
| `ringbuffer_delete` | `0`、`EINVAL` |
| `ringbuffer_reset` | `0`、`EINVAL` |
| `ringbuffer_data_len` | 当前可读字节数 |
| `ringbuffer_putchar/getchar` | `0`、参数错误或满/空错误 |
| `ringbuffer_put/get` | 实际传输字节数 |
| `ringbuffer_dma_update` | `0`、`EINVAL`、`ENOSPC` |

## 动态对象

`ringbuffer_create(buffer, size)` 只为 `struct ringbuffer` 分配内存，并复用
`ringbuffer_init()` 建立状态。`buffer` 始终是调用方持有的借用后备区；
`ringbuffer_delete()` 只释放动态对象并将调用方句柄置为 `NULL`，不会释放或
清空后备区。删除前，调用方必须停止 DMA、ISR 和任务对该对象的全部访问。
只有 `ringbuffer_create()` 返回的对象可以传给 `ringbuffer_delete()`。

## 验证边界

SIL 穷举容量 0..256 及每个有效容量内的读写长度，覆盖回绕、满空、DMA 边界、
双实例、一百万次固定种子顺序操作和 200000 字节真实 pthread SPSC 传输。
`uint32_t` 全域与任意并发调度序列不可有限穷举；目标原子是否无锁、ISR 延迟
和 DMA 缓存一致性仍须在每种 MCU/工具链上验证。
