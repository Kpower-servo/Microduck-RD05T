/// @file  task.c
/// @brief 协作式任务调度器实现。
#include "task.h"

#include <stdlib.h>

error_t task_init(task_t self)
{
    TASK_ASSERT(self != NULL, EINVAL);

    /* 先清零非原子字段 */
    self->total_us = 0U;
    self->index = 0U;
    self->in_callback = false;
#if ONCE_TASK_MAX_NUM > 0
    for (uint32_t i = 0U; i < ONCE_TASK_MAX_NUM; i++)
    {
        self->once[i].hook = NULL;
        self->once[i].last_us = 0U;
    }
#endif
#if CYCLE_TASK_MAX_NUM > 0
    for (uint32_t i = 0U; i < CYCLE_TASK_MAX_NUM; i++)
    {
        self->cycle[i].hook = NULL;
        self->cycle[i].cycle = 0U;
        self->cycle[i].count = 0U;
    }
#endif
#if ONCE_TASK_MAX_NUM > 0
    for (uint32_t i = 0U; i < ONCE_TASK_MAX_NUM; i++)
    {
        atomic_init(&self->once[i].registered, false);
        atomic_init(&self->once[i].pending, false);
    }
#endif

    return 0;
}

task_t task_create(void)
{
    task_t self = (task_t)malloc(sizeof(struct task));

    if (self == NULL)
    {
        return NULL;
    }
    if (task_init(self) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t task_delete(task_t *self)
{
    TASK_ASSERT(self != NULL, EINVAL);
    TASK_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

error_t task_on_step(task_t self, uint32_t elapsed_us)
{
    TASK_ASSERT(self != NULL, EINVAL);

    self->total_us += elapsed_us;

#if ONCE_TASK_MAX_NUM > 0
    uint32_t index;
    void (*hook)(uint32_t);
    for (index = 0U; index < ONCE_TASK_MAX_NUM; index++)
    {
        if (!atomic_load_explicit(&self->once[index].pending,
                                  memory_order_acquire))
        {
            continue;
        }
        if (!atomic_exchange_explicit(&self->once[index].pending, false,
                                      memory_order_acq_rel))
        {
            continue;
        }
        hook = self->once[index].hook;

        if (hook)
        {
            const uint32_t since = self->total_us - self->once[index].last_us;
            self->once[index].last_us = self->total_us;
            hook(since);
        }
    }
#endif

#if CYCLE_TASK_MAX_NUM > 0
    for (self->index = 0U; self->index < CYCLE_TASK_MAX_NUM; self->index++)
    {
        if (!self->cycle[self->index].hook)
        {
            continue;
        }
        if (!self->cycle[self->index].cycle)
        {
            self->in_callback = true;
            self->cycle[self->index].hook(elapsed_us);
            self->in_callback = false;
            continue;
        }
        if (!self->cycle[self->index].count)
        {
            /* 注册后的首次调用：此时尚未消耗任何时间，
               因此该间隔就是自注册以来经过的时间。 */
            self->cycle[self->index].count = self->cycle[self->index].cycle;
            self->in_callback = true;
            self->cycle[self->index].hook(elapsed_us);
            self->in_callback = false;
        }
        else if (self->cycle[self->index].count <= elapsed_us)
        {
            /* 倒计时自完整周期开始递减，因此 cycle - count 就是自上一次调用
               以来已消耗的时间，再加上本步经过的 elapsed_us 即为两次调用
               之间的实际间隔。 */
            const uint32_t interval = self->cycle[self->index].cycle -
                                      self->cycle[self->index].count + elapsed_us;
            self->cycle[self->index].count = self->cycle[self->index].cycle;
            self->in_callback = true;
            self->cycle[self->index].hook(interval);
            self->in_callback = false;
        }
        else
        {
            self->cycle[self->index].count -= elapsed_us;
        }
    }
    self->index = CYCLE_TASK_MAX_NUM;
#endif

    return 0;
}

error_t task_delay(task_t self, uint32_t delay_us)
{
    TASK_ASSERT(self != NULL, EINVAL);
#if CYCLE_TASK_MAX_NUM > 0
    if (!self->in_callback || self->index >= CYCLE_TASK_MAX_NUM)
    {
        return EINVAL;
    }
    /* 替换运行中槽位的剩余倒计时，使该任务从此刻起 delay_us 后触发，
     * 而不是在原有的周期边界处触发。 */
    self->cycle[self->index].count = delay_us;
    return 0;
#else
    (void)self;
    (void)delay_us;
    return ENOTSUP;
#endif
}

error_t task_once_trigger(task_t self, uint32_t index)
{
    TASK_ASSERT(self != NULL, EINVAL);
#if ONCE_TASK_MAX_NUM > 0
    if (index >= ONCE_TASK_MAX_NUM)
    {
        return EINVAL;
    }
    if (!atomic_load_explicit(&self->once[index].registered,
                              memory_order_acquire))
    {
        return EINVAL;
    }
    atomic_store_explicit(&self->once[index].pending, true,
                          memory_order_release);
    return 0;
#else
    (void)self;
    (void)index;
    return ENOTSUP;
#endif
}

error_t task_once_register(task_t self, void (*hook)(uint32_t elapsed_us), uint32_t *out_index)
{
    TASK_ASSERT(self != NULL, EINVAL);
    TASK_ASSERT(hook != NULL, EINVAL);

    if (out_index)
    {
        *out_index = UINT32_MAX;
    }

#if ONCE_TASK_MAX_NUM > 0
    uint32_t index;
    for (index = 0U; index < ONCE_TASK_MAX_NUM; index++)
    {
        if (atomic_load_explicit(&self->once[index].registered,
                                 memory_order_acquire))
        {
            continue;
        }
        self->once[index].hook = hook;
        self->once[index].last_us = self->total_us;
        atomic_store_explicit(&self->once[index].registered, true,
                              memory_order_release);
        atomic_store_explicit(&self->once[index].pending, true,
                              memory_order_release);
        if (out_index)
        {
            *out_index = index;
        }
        return 0;
    }
    return ENOSPC;
#else
    (void)self;
    (void)hook;
    (void)out_index;
    return ENOTSUP;
#endif
}

error_t task_cycle_register(task_t self, void (*hook)(uint32_t elapsed_us), uint32_t cycle_us)
{
    TASK_ASSERT(self != NULL, EINVAL);
    TASK_ASSERT(hook != NULL, EINVAL);

#if CYCLE_TASK_MAX_NUM > 0
    uint32_t index;
    for (index = 0U; index < CYCLE_TASK_MAX_NUM; index++)
    {
        if (self->cycle[index].hook)
        {
            continue;
        }
        self->cycle[index].hook = hook;
        self->cycle[index].cycle = cycle_us;
        self->cycle[index].count = 0U;
        return 0;
    }
    return ENOSPC;
#else
    (void)self;
    (void)hook;
    (void)cycle_us;
    return ENOTSUP;
#endif
}
