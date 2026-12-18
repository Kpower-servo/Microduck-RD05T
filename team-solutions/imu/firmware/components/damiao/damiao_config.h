#ifndef _DAMIAO_CONFIG_H_
#define _DAMIAO_CONFIG_H_

#define DAMIAO_ASSERT_MODE_NONE 0U
#define DAMIAO_ASSERT_MODE_RETURN 1U
#define DAMIAO_ASSERT_MODE_LOOP 2U

#ifndef DAMIAO_ASSERT_MODE
#define DAMIAO_ASSERT_MODE DAMIAO_ASSERT_MODE_RETURN
#endif

#if DAMIAO_ASSERT_MODE == DAMIAO_ASSERT_MODE_LOOP
#define DAMIAO_ASSERT(cond, err) \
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
#elif DAMIAO_ASSERT_MODE == DAMIAO_ASSERT_MODE_RETURN
#define DAMIAO_ASSERT(cond, err) \
    do                           \
    {                            \
        if (!(cond))             \
        {                        \
            return (err);        \
        }                        \
    } while (0)
#elif DAMIAO_ASSERT_MODE == DAMIAO_ASSERT_MODE_NONE
#define DAMIAO_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported DAMIAO_ASSERT_MODE"
#endif

#endif /* _DAMIAO_CONFIG_H_ */
