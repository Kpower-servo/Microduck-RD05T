/// @file  task.h
/// @brief 协作式任务调度器接口。
#ifndef _TASK_H_
#define _TASK_H_

#include "task_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化任务调度器对象。
/// @details 首次初始化时对象可以包含任意字节。仅当对象处于静止状态时才支持
///          重新初始化。
/// @param self [in,out] 调用方持有的任务调度器对象，且当前没有正在进行的
///                     API 调用或回调。
/// @return 成功返回 0，对象为 NULL 时返回 `EINVAL`。
error_t task_init(task_t self);

/// @brief 分配并初始化一个任务调度器对象。
/// @return 成功时返回分配到的对象指针，分配或初始化失败时返回 NULL。
task_t task_create(void);

/// @brief 释放动态分配的任务调度器对象。
/// @details 只有 `task_create` 返回的对象才允许删除。调用方必须保证删除期间及
///          删除之后没有回调处于活动状态，也没有任何线程或 ISR 能访问该对象。
/// @param self [in,out] 所持有对象指针的地址；成功后置为 NULL。
/// @return 成功返回 0，参数或对象指针为 NULL 时返回 `EINVAL`。
error_t task_delete(task_t *self);

/// @brief 推进调度器并运行到期任务。
/// @details 单上下文操作，每个调度步调用一次。它把 `elapsed_us` 累加到单调
///          时间基准上，先运行所有待处理的一次性任务，再运行所有倒计时已到期
///          的周期任务。倒计时按增量消耗，因此无论驱动频率低还是极高，结果
///          完全一致。回调不得重入本函数，也不得调用同一实例的生命周期操作。
/// @param self [in,out] 任务调度器对象。
/// @param elapsed_us [in] 距上一次调用经过的微秒数。
/// @return 成功返回 0，对象为 NULL 时返回 `EINVAL`。
error_t task_on_step(task_t self, uint32_t elapsed_us);

/// @brief 延迟当前正在运行的周期任务。
/// @details 仅在周期非零的周期回调内部才有意义；`cycle == 0` 的任务每个调度
///          步都会运行，不受影响。它改写当前运行槽位的剩余倒计时，因此该
///          任务将从此刻起 `delay_us` 后触发，而不是在周期边界处触发。
/// @param self [in,out] 任务调度器对象。
/// @param delay_us [in] 新的倒计时，单位微秒。
/// @return 成功返回 0，在周期回调之外调用时返回 `EINVAL`，功能被关闭时返回
///         `ENOTSUP`。
error_t task_delay(task_t self, uint32_t delay_us);

/// @brief 按索引触发一次性任务。
/// @param self [in,out] 任务调度器对象。
/// @param index [in] 一次性任务索引。
/// @return 成功返回 0，索引无效或未注册时返回 `EINVAL`，功能被关闭时返回
///         `ENOTSUP`。
error_t task_once_trigger(task_t self, uint32_t index);

/// @brief 注册一次性任务回调。
/// @param self [in,out] 任务调度器对象。
/// @param hook [in] 必需的同步回调，保留至调度器静止后重新初始化；它收到距
///                  上一次调用经过的微秒数。回调期间禁止调用同一实例的生命
///                  周期接口，也禁止重入 step。
/// @param out_index [out] 可选的已注册槽位索引。
/// @return 成功返回 0，输入无效时返回 `EINVAL`，槽位已满时返回 `ENOSPC`，
///         一次性任务被关闭时返回 `ENOTSUP`。
error_t task_once_register(task_t self, void (*hook)(uint32_t elapsed_us), uint32_t *out_index);

/// @brief 注册周期任务回调。
/// @param self [in,out] 任务调度器对象。
/// @param hook [in] 必需的同步回调，保留至调度器静止后重新初始化；它收到距
///                  上一次调用经过的微秒数，可以调用 task_delay，但回调期间
///                  禁止调用同一实例的生命周期接口，也禁止重入 step。
/// @param cycle_us [in] 触发周期，单位微秒；0 表示每个 step 都执行该回调。
/// @return 成功返回 0，输入无效时返回 `EINVAL`，槽位已满时返回 `ENOSPC`，
///         周期任务被关闭时返回 `ENOTSUP`。
error_t task_cycle_register(task_t self, void (*hook)(uint32_t elapsed_us), uint32_t cycle_us);

#ifdef __cplusplus
}
#endif

#endif /* _TASK_H_ */
