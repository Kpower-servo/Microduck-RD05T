#ifndef _MD5_CONFIG_H_
#define _MD5_CONFIG_H_

#define MD5_ASSERT_MODE_NONE 0U
#define MD5_ASSERT_MODE_RETURN 1U
#define MD5_ASSERT_MODE_LOOP 2U

#ifndef MD5_ASSERT_MODE
#define MD5_ASSERT_MODE MD5_ASSERT_MODE_RETURN
#endif

#if MD5_ASSERT_MODE == MD5_ASSERT_MODE_LOOP
#define MD5_ASSERT(cond, err) \
    do                        \
    {                         \
        if (!(cond))          \
        {                     \
            while (1)         \
            {                 \
                ;             \
            }                 \
        }                     \
    } while (0)
#elif MD5_ASSERT_MODE == MD5_ASSERT_MODE_RETURN
#define MD5_ASSERT(cond, err) \
    do                        \
    {                         \
        if (!(cond))          \
        {                     \
            return (err);     \
        }                     \
    } while (0)
#elif MD5_ASSERT_MODE == MD5_ASSERT_MODE_NONE
#define MD5_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported MD5_ASSERT_MODE"
#endif

#endif /* _MD5_CONFIG_H_ */
