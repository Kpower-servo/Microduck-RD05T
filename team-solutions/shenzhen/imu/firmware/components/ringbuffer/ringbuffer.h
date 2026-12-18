/// @file  ringbuffer.h
/// @brief 无锁环形缓冲区接口。
#ifndef _RINGBUFFER_H_
#define _RINGBUFFER_H_

#include "ringbuffer_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化环形缓冲区对象。
/// @param self [in,out] 调用方持有的环形缓冲区对象。
/// @param buffer [in,out] 调用方持有的后备内存，在对象存活期间始终保留。
/// @param size [in] 后备内存大小，单位字节；向下对齐到四字节的倍数，且结果必须至少为四字节。
/// @return 成功返回 0，输入无效或大小不受支持时返回 `EINVAL`。
error_t ringbuffer_init(ringbuffer_t self, uint8_t *buffer, uint32_t size);

/// @brief 分配并初始化一个环形缓冲区对象。
/// @param buffer [in,out] 调用方持有的后备内存，在对象存活期间始终保留。
/// @param size [in] 后备内存大小，单位字节；校验规则与 `ringbuffer_init` 相同。
/// @return 成功时返回分配到的对象指针，分配或初始化失败时返回 NULL。
ringbuffer_t ringbuffer_create(uint8_t *buffer, uint32_t size);

/// @brief 释放动态分配的环形缓冲区对象。
/// @details 只有 `ringbuffer_create` 返回的对象才允许删除。调用方必须在删除前
///          停止对该对象的并发访问。借用的后备缓冲区永远不会被释放。
/// @param self [in,out] 所持有对象指针的地址；成功后置为 NULL。
/// @return 成功返回 0，参数或对象指针为 NULL 时返回 `EINVAL`。
error_t ringbuffer_delete(ringbuffer_t *self);

/// @brief 将读写指针复位到空状态。
/// @param self [in,out] 环形缓冲区对象。
/// @return 成功返回 0，对象为 NULL 时返回 `EINVAL`。
error_t ringbuffer_reset(ringbuffer_t self);

/// @brief 获取缓冲区中当前的数据长度。
/// @param self [in] 环形缓冲区对象。
/// @return 当前有效数据长度。
uint32_t ringbuffer_data_len(ringbuffer_t self);

/// @brief 向缓冲区写入一个字节。
/// @param self [in,out] 环形缓冲区对象。
/// @param data [in] 输入字节。
/// @return 成功返回 0，输入无效时返回 `EINVAL`，缓冲区满时返回 `ENOSPC`。
error_t ringbuffer_putchar(ringbuffer_t self, uint8_t data);

/// @brief 从缓冲区读出一个字节。
/// @param self [in,out] 环形缓冲区对象。
/// @param data [out] 输出字节。
/// @return 成功返回 0，输入无效时返回 `EINVAL`，缓冲区空时返回 `ENODEV`。
error_t ringbuffer_getchar(ringbuffer_t self, uint8_t *data);

/// @brief 从缓冲区读取字节。
/// @param self [in,out] 环形缓冲区对象。
/// @param buffer [out] 目标缓冲区。
/// @param length [in] 最多读取的字节数。
/// @return 实际读取的字节数。
uint32_t ringbuffer_get(ringbuffer_t self, void *buffer, uint32_t length);

/// @brief 向缓冲区写入字节。
/// @param self [in,out] 环形缓冲区对象。
/// @param data [in] 源缓冲区。
/// @param length [in] 请求写入的字节数。
/// @return 实际写入的字节数。
uint32_t ringbuffer_put(ringbuffer_t self, const void *data, uint32_t length);

/// @brief 根据 DMA 目标地址更新环形缓冲区的写指针。
/// @details 该 API 用于 DMA 循环接收场景，内存由 DMA 直接填充。
/// @param self [in,out] 环形缓冲区对象。
/// @param dma_addr [in] 当前 DMA 目标地址。
/// @param last_dma_addr [in] 上次采样到的 DMA 目标地址。
/// @return 成功返回 0，地址或范围无效时返回 `EINVAL`，发生溢出时返回 `ENOSPC`。
error_t ringbuffer_dma_update(ringbuffer_t self, uintptr_t dma_addr, uintptr_t last_dma_addr);

#ifdef __cplusplus
}
#endif

#endif /* _RINGBUFFER_H_ */
