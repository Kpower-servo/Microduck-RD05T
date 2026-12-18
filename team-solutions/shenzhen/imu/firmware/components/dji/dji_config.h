#ifndef _DJI_CONFIG_H_
#define _DJI_CONFIG_H_

/* 第 1 节：断言模式常量与默认值。 */

#define DJI_ASSERT_MODE_NONE 0U
#define DJI_ASSERT_MODE_RETURN 1U
#define DJI_ASSERT_MODE_LOOP 2U

#ifndef DJI_ASSERT_MODE
#define DJI_ASSERT_MODE DJI_ASSERT_MODE_RETURN
#endif

/* 第 2 节：调用方可调的默认值。 */

#ifndef DJI_BUFFER_SIZE
#define DJI_BUFFER_SIZE 256U
#endif

/* 第 3 节：编译期范围校验。 */

#if DJI_BUFFER_SIZE < 15U
#error "DJI_BUFFER_SIZE must be at least 15 (minimum frame size: 13-byte header + 2-byte CRC16)"
#endif

#if DJI_BUFFER_SIZE > 8191U
#error "DJI_BUFFER_SIZE exceeds the 13-bit wire length field maximum (8191)"
#endif

/* 第 4 节：断言宏的实现。 */

#if DJI_ASSERT_MODE == DJI_ASSERT_MODE_LOOP
#define DJI_ASSERT(cond, err) \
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
#elif DJI_ASSERT_MODE == DJI_ASSERT_MODE_RETURN
#define DJI_ASSERT(cond, err) \
    do                        \
    {                         \
        if (!(cond))          \
        {                     \
            return (err);     \
        }                     \
    } while (0)
#elif DJI_ASSERT_MODE == DJI_ASSERT_MODE_NONE
#define DJI_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported DJI_ASSERT_MODE"
#endif

#endif /* _DJI_CONFIG_H_ */
