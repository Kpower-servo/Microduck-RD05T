/// @file  ringbuffer_define.h
/// @brief 公开的环形缓冲区对象定义。
#ifndef _RINGBUFFER_DEFINE_H_
#define _RINGBUFFER_DEFINE_H_

#include "ringbuffer_config.h"

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>

#if !defined(__error_t_defined) && !defined(_ERROR_T_DEFINED)
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

/// @brief 环形缓冲区对象。
/// @details read_state / write_state 把镜像位（bit 31）和索引（bit 0-30）打包进
/// 同一个 uint32_t，因此在 Cortex-M 上指针前进始终是一次 32 位原子存储。
typedef struct ringbuffer
{
    uint8_t *buffer_ptr;
    _Atomic uint32_t read_state;
    _Atomic uint32_t write_state;
    uint32_t buffer_size;
} *ringbuffer_t;

_Static_assert(sizeof(_Atomic uint32_t) == sizeof(uint32_t),
               "atomic_uint32_t width must match uint32_t for lock-free operation");
_Static_assert(_Alignof(_Atomic uint32_t) >= _Alignof(uint32_t),
               "atomic_uint32_t alignment must be at least uint32_t alignment");
_Static_assert(offsetof(struct ringbuffer, read_state) % sizeof(uint32_t) == 0U,
               "read_state must be naturally aligned for atomic load/store");
_Static_assert(offsetof(struct ringbuffer, write_state) % sizeof(uint32_t) == 0U,
               "write_state must be naturally aligned for atomic load/store");

#endif /* _RINGBUFFER_DEFINE_H_ */
