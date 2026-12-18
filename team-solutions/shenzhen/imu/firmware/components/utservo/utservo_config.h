#ifndef _UTSERVO_CONFIG_H_
#define _UTSERVO_CONFIG_H_

/* === 1. 断言模式常量与默认选择 === */

#define UTSERVO_ASSERT_MODE_NONE   0U
#define UTSERVO_ASSERT_MODE_RETURN 1U
#define UTSERVO_ASSERT_MODE_LOOP   2U

#ifndef UTSERVO_ASSERT_MODE
#define UTSERVO_ASSERT_MODE UTSERVO_ASSERT_MODE_RETURN
#endif

/* === 2. 调用方可调的默认值 === */

/* （目前没有可调值） */

/* === 3. 编译期范围与组合校验 === */

/* （目前不需要编译期校验） */

/* === 4. UTSERVO_ASSERT(cond, err) 的实现 === */

#if UTSERVO_ASSERT_MODE == UTSERVO_ASSERT_MODE_LOOP
#define UTSERVO_ASSERT(cond, err) \
    do                           \
    {                            \
        if (!(cond))             \
        {                        \
            while (1)            \
            {                    \
                ;                \
            }                    \
        }                        \
    } while (0)
#elif UTSERVO_ASSERT_MODE == UTSERVO_ASSERT_MODE_RETURN
#define UTSERVO_ASSERT(cond, err) \
    do                           \
    {                            \
        if (!(cond))             \
        {                        \
            return (err);        \
        }                        \
    } while (0)
#elif UTSERVO_ASSERT_MODE == UTSERVO_ASSERT_MODE_NONE
#define UTSERVO_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported UTSERVO_ASSERT_MODE"
#endif

#endif /* _UTSERVO_CONFIG_H_ */
