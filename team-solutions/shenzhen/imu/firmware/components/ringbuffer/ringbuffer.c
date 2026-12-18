/// @file  ringbuffer.c
/// @brief 无锁环形缓冲区实现。
#include "ringbuffer.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/* bit 31 = 镜像标志位，bit 0-30 = 索引。 */
#define RB_MIRROR_BIT (0x80000000UL)
#define RB_INDEX_MASK (0x7FFFFFFFUL)
#define RB_INDEX(s) ((s) & RB_INDEX_MASK)
#define RB_FLIP(s, idx) ((((s) ^ RB_MIRROR_BIT) & RB_MIRROR_BIT) | (idx))
#define RB_KEEP(s, idx) (((s) & RB_MIRROR_BIT) | (idx))

/// @brief 基于同一份一致性状态快照返回可写容量。
static uint32_t _ringbuffer_space_len(ringbuffer_t self);

static uint32_t _ringbuffer_space_len(ringbuffer_t self)
{
    uint32_t data_len;

    if (self->buffer_size == 0U)
    {
        return 0U;
    }

    data_len = ringbuffer_data_len(self);
    return (uint32_t)self->buffer_size - data_len;
}

error_t ringbuffer_init(ringbuffer_t self, uint8_t *buffer, uint32_t size)
{
    uint32_t aligned_size;

    RINGBUFFER_ASSERT(self != NULL, EINVAL);
    RINGBUFFER_ASSERT(buffer != NULL, EINVAL);

    if (size > (RB_INDEX_MASK + 1U))
    {
        return EINVAL;
    }

    aligned_size = size & 0xFFFFFFFCu;
    if (aligned_size == 0U)
    {
        return EINVAL;
    }

    atomic_init(&self->read_state, 0U);
    atomic_init(&self->write_state, 0U);

    self->buffer_ptr = buffer;
    self->buffer_size = aligned_size;
    return 0;
}

ringbuffer_t ringbuffer_create(uint8_t *buffer, uint32_t size)
{
    ringbuffer_t self;

    if (buffer == NULL)
    {
        return NULL;
    }
    self = (ringbuffer_t)malloc(sizeof(struct ringbuffer));
    if (self == NULL)
    {
        return NULL;
    }
    if (ringbuffer_init(self, buffer, size) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t ringbuffer_delete(ringbuffer_t *self)
{
    RINGBUFFER_ASSERT(self != NULL, EINVAL);
    RINGBUFFER_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

error_t ringbuffer_reset(ringbuffer_t self)
{
    RINGBUFFER_ASSERT(self != NULL, EINVAL);

    atomic_store_explicit(&self->read_state, 0U, memory_order_relaxed);
    atomic_store_explicit(&self->write_state, 0U, memory_order_relaxed);
    return 0;
}

uint32_t ringbuffer_data_len(ringbuffer_t self)
{
    uint32_t rs_before;
    uint32_t rs;
    uint32_t ws;
    uint32_t ri;
    uint32_t wi;

    RINGBUFFER_ASSERT(self != NULL, 0U);

    do
    {
        rs_before = atomic_load_explicit(&self->read_state,
                                         memory_order_acquire);
        ws = atomic_load_explicit(&self->write_state, memory_order_acquire);
        rs = atomic_load_explicit(&self->read_state, memory_order_acquire);
    } while (rs_before != rs);

    ri = RB_INDEX(rs);
    wi = RB_INDEX(ws);
    if (ri == wi)
    {
        if ((rs & RB_MIRROR_BIT) == (ws & RB_MIRROR_BIT))
        {
            return 0U;
        }
        return self->buffer_size;
    }

    if (wi > ri)
    {
        return wi - ri;
    }

    return self->buffer_size - (ri - wi);
}

error_t ringbuffer_putchar(ringbuffer_t self, uint8_t data)
{
    uint32_t ws;
    uint32_t wi;

    RINGBUFFER_ASSERT(self != NULL, EINVAL);

    if (_ringbuffer_space_len(self) == 0)
    {
        return ENOSPC;
    }

    ws = atomic_load_explicit(&self->write_state, memory_order_relaxed);
    wi = RB_INDEX(ws);
    self->buffer_ptr[wi] = data;

    if (wi == (uint32_t)self->buffer_size - 1u)
    {
        atomic_store_explicit(&self->write_state, RB_FLIP(ws, 0), memory_order_release);
    }
    else
    {
        atomic_store_explicit(&self->write_state, ws + 1U, memory_order_release);
    }

    return 0;
}

error_t ringbuffer_getchar(ringbuffer_t self, uint8_t *data)
{
    uint32_t rs;
    uint32_t ri;

    RINGBUFFER_ASSERT(self != NULL, EINVAL);
    RINGBUFFER_ASSERT(data != NULL, EINVAL);

    if (ringbuffer_data_len(self) == 0)
    {
        return ENODEV;
    }

    rs = atomic_load_explicit(&self->read_state, memory_order_relaxed);
    ri = RB_INDEX(rs);
    *data = self->buffer_ptr[ri];

    if (ri == (uint32_t)self->buffer_size - 1u)
    {
        atomic_store_explicit(&self->read_state, RB_FLIP(rs, 0), memory_order_release);
    }
    else
    {
        atomic_store_explicit(&self->read_state, rs + 1U, memory_order_release);
    }

    return 0;
}

uint32_t ringbuffer_get(ringbuffer_t self, void *buffer, uint32_t length)
{
    uint32_t size;
    uint32_t rs;
    uint32_t ri;
    uint8_t *p = (uint8_t *)buffer;

    RINGBUFFER_ASSERT(self != NULL, 0U);
    RINGBUFFER_ASSERT(buffer != NULL, 0U);

    if (length == 0)
    {
        return 0u;
    }

    size = ringbuffer_data_len(self);
    if (size == 0)
    {
        return 0u;
    }

    if (size < length)
    {
        length = size;
    }

    rs = atomic_load_explicit(&self->read_state, memory_order_relaxed);
    ri = RB_INDEX(rs);

    if ((uint32_t)self->buffer_size - ri > length)
    {
        memcpy(p, &self->buffer_ptr[ri], length);
        atomic_store_explicit(&self->read_state, RB_KEEP(rs, ri + length), memory_order_release);
        return length;
    }

    memcpy(&p[0],
           &self->buffer_ptr[ri],
           (uint32_t)self->buffer_size - ri);
    memcpy(&p[(uint32_t)self->buffer_size - ri],
           &self->buffer_ptr[0],
           length - ((uint32_t)self->buffer_size - ri));

    atomic_store_explicit(&self->read_state,
                          RB_FLIP(rs, length - ((uint32_t)self->buffer_size - ri)),
                          memory_order_release);

    return length;
}

uint32_t ringbuffer_put(ringbuffer_t self, const void *data, uint32_t length)
{
    uint32_t space;
    uint32_t ws;
    uint32_t wi;
    const uint8_t *ptr = (const uint8_t *)data;

    RINGBUFFER_ASSERT(self != NULL, 0U);
    RINGBUFFER_ASSERT(data != NULL, 0U);

    if (length == 0)
    {
        return 0u;
    }

    space = _ringbuffer_space_len(self);

    if (space == 0)
    {
        return 0u;
    }

    if (space < length)
    {
        length = space;
    }

    ws = atomic_load_explicit(&self->write_state, memory_order_relaxed);
    wi = RB_INDEX(ws);

    if ((uint32_t)self->buffer_size - wi > length)
    {
        memcpy(&self->buffer_ptr[wi], data, length);
        atomic_store_explicit(&self->write_state, RB_KEEP(ws, wi + length), memory_order_release);
        return length;
    }

    memcpy(&self->buffer_ptr[wi],
           &ptr[0],
           (uint32_t)self->buffer_size - wi);
    memcpy(&self->buffer_ptr[0],
           &ptr[(uint32_t)self->buffer_size - wi],
           length - ((uint32_t)self->buffer_size - wi));

    atomic_store_explicit(&self->write_state,
                          RB_FLIP(ws, length - ((uint32_t)self->buffer_size - wi)),
                          memory_order_release);

    return length;
}

error_t ringbuffer_dma_update(ringbuffer_t self, uintptr_t dma_addr, uintptr_t last_dma_addr)
{
    uint32_t size;
    uintptr_t base_addr;
    uintptr_t end_addr;
    uintptr_t last_addr;
    uint32_t curr_offset;
    uint32_t last_offset;
    uint32_t produced_len;
    uint32_t ws;
    uint32_t next_index;

    RINGBUFFER_ASSERT(self != NULL, EINVAL);

    size = (uint32_t)self->buffer_size;
    if (size == 0U)
    {
        return EINVAL;
    }
    base_addr = (uintptr_t)self->buffer_ptr;
    if ((uintptr_t)size > (UINTPTR_MAX - base_addr))
    {
        return EINVAL;
    }
    end_addr = base_addr + size;

    if (dma_addr == end_addr)
    {
        dma_addr = base_addr;
    }
    if ((dma_addr < base_addr) || (dma_addr >= end_addr))
    {
        return EINVAL;
    }

    last_addr = last_dma_addr;
    if (last_addr == end_addr)
    {
        last_addr = base_addr;
    }
    if (last_addr < base_addr || last_addr >= end_addr)
    {
        return EINVAL;
    }

    curr_offset = (uint32_t)(dma_addr - base_addr);
    last_offset = (uint32_t)(last_addr - base_addr);
    ws = atomic_load_explicit(&self->write_state, memory_order_relaxed);
    if (last_offset != RB_INDEX(ws))
    {
        return EINVAL;
    }
    if (curr_offset >= last_offset)
    {
        produced_len = curr_offset - last_offset;
    }
    else
    {
        produced_len = (size - last_offset) + curr_offset;
    }

    if (produced_len == 0u)
    {
        return 0;
    }

    if (produced_len > _ringbuffer_space_len(self))
    {
        return ENOSPC;
    }

    next_index = RB_INDEX(ws) + produced_len;
    if (next_index >= size)
    {
        next_index -= size;
        atomic_store_explicit(&self->write_state, RB_FLIP(ws, next_index), memory_order_release);
    }
    else
    {
        atomic_store_explicit(&self->write_state, RB_KEEP(ws, next_index), memory_order_release);
    }
    return 0;
}
