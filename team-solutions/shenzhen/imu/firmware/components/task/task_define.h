/// @file  task_define.h
/// @brief 公开的协作式调度器对象定义。
#ifndef _TASK_DEFINE_H_
#define _TASK_DEFINE_H_

#include "task_config.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

#if !defined(__error_t_defined) && !defined(_ERROR_T_DEFINED)
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

typedef struct task
{
    uint32_t total_us; ///< 单调递增的已用微秒累加器，仅由 task_on_step 推进。
    bool in_callback;
    uint32_t index;    ///< 当前周期槽位游标；同时用于约束 task_delay 的调用上下文。

#if ONCE_TASK_MAX_NUM > 0
    struct
    {
        _Atomic bool registered;
        _Atomic bool pending;
        void (*hook)(uint32_t elapsed_us); ///< 由 task_on_step 同步调用；收到距上一次调用经过的微秒数。
        uint32_t last_us;                  ///< 上一次调用时刻的 total_us。
    } once[ONCE_TASK_MAX_NUM];
#endif

#if CYCLE_TASK_MAX_NUM > 0
    struct
    {
        uint32_t count;   ///< 距下一次调用还剩的微秒数。
        uint32_t cycle;   ///< 周期，单位微秒；0 表示每个 step 都调用。
        void (*hook)(uint32_t elapsed_us); ///< 由 task_on_step 同步调用；收到距上一次调用经过的微秒数。
    } cycle[CYCLE_TASK_MAX_NUM];
#endif
} *task_t;

#endif /* _TASK_DEFINE_H_ */
