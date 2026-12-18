#ifndef _NVSTORE_CONFIG_H_
#define _NVSTORE_CONFIG_H_

#define NVSTORE_ASSERT_MODE_NONE 0U
#define NVSTORE_ASSERT_MODE_RETURN 1U
#define NVSTORE_ASSERT_MODE_LOOP 2U

#ifndef NVSTORE_ASSERT_MODE
#define NVSTORE_ASSERT_MODE NVSTORE_ASSERT_MODE_RETURN
#endif

#if NVSTORE_ASSERT_MODE == NVSTORE_ASSERT_MODE_LOOP
#define NVSTORE_ASSERT(cond, err) \
    do                            \
    {                             \
        if (!(cond))              \
        {                         \
            while (1)             \
            {                     \
                ;                 \
            }                     \
        }                         \
    } while (0)
#elif NVSTORE_ASSERT_MODE == NVSTORE_ASSERT_MODE_RETURN
#define NVSTORE_ASSERT(cond, err) \
    do                            \
    {                             \
        if (!(cond))              \
        {                         \
            return (err);         \
        }                         \
    } while (0)
#elif NVSTORE_ASSERT_MODE == NVSTORE_ASSERT_MODE_NONE
#define NVSTORE_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported NVSTORE_ASSERT_MODE"
#endif

#endif /* _NVSTORE_CONFIG_H_ */
