#ifndef _TASK_CONFIG_H_
#define _TASK_CONFIG_H_

/* 第 1 节：断言模式常量与默认值。 */

#define TASK_ASSERT_MODE_NONE 0U
#define TASK_ASSERT_MODE_RETURN 1U
#define TASK_ASSERT_MODE_LOOP 2U

#ifndef TASK_ASSERT_MODE
#define TASK_ASSERT_MODE TASK_ASSERT_MODE_RETURN
#endif

/* 第 2 节：调用方可调的默认值。 */

#ifndef ONCE_TASK_MAX_NUM
#define ONCE_TASK_MAX_NUM 0
#endif

#ifndef CYCLE_TASK_MAX_NUM
#define CYCLE_TASK_MAX_NUM 4
#endif

/* 第 3 节：编译期范围与组合校验。
   槽位索引为 uint32_t；[0, UINT32_MAX] 区间内的所有取值都合法。
   最终生成的 struct task 所占内存由调用方负责规划。 */

/* 第 4 节：断言宏实现。 */

#if TASK_ASSERT_MODE == TASK_ASSERT_MODE_LOOP
#define TASK_ASSERT(cond, err) \
    do                         \
    {                          \
        if (!(cond))           \
        {                      \
            while (1)          \
            {                  \
                ;              \
            }                  \
        }                      \
    } while (0)
#elif TASK_ASSERT_MODE == TASK_ASSERT_MODE_RETURN
#define TASK_ASSERT(cond, err) \
    do                         \
    {                          \
        if (!(cond))           \
        {                      \
            return (err);      \
        }                      \
    } while (0)
#elif TASK_ASSERT_MODE == TASK_ASSERT_MODE_NONE
#define TASK_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported TASK_ASSERT_MODE"
#endif

#endif /* _TASK_CONFIG_H_ */
