#ifndef _RINGBUFFER_CONFIG_H_
#define _RINGBUFFER_CONFIG_H_

#define RINGBUFFER_ASSERT_MODE_NONE 0U
#define RINGBUFFER_ASSERT_MODE_RETURN 1U
#define RINGBUFFER_ASSERT_MODE_LOOP 2U

/// @brief ringbuffer 断言处理的默认策略；2U 为死循环模式。
#ifndef RINGBUFFER_ASSERT_MODE
#define RINGBUFFER_ASSERT_MODE RINGBUFFER_ASSERT_MODE_LOOP
#endif

#if RINGBUFFER_ASSERT_MODE == RINGBUFFER_ASSERT_MODE_LOOP
#define RINGBUFFER_ASSERT(cond, err) \
    do                               \
    {                                \
        if (!(cond))                 \
        {                            \
            while (1)                \
            {                        \
                ;                    \
            }                        \
        }                            \
    } while (0)
#elif RINGBUFFER_ASSERT_MODE == RINGBUFFER_ASSERT_MODE_RETURN
#define RINGBUFFER_ASSERT(cond, err) \
    do                               \
    {                                \
        if (!(cond))                 \
        {                            \
            return (err);            \
        }                            \
    } while (0)
#elif RINGBUFFER_ASSERT_MODE == RINGBUFFER_ASSERT_MODE_NONE
#define RINGBUFFER_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported RINGBUFFER_ASSERT_MODE"
#endif

#endif /* _RINGBUFFER_CONFIG_H_ */
