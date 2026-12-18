#ifndef _J1939_CONFIG_H_
#define _J1939_CONFIG_H_

/* 第 1 节：断言模式常量与默认值。 */

#define J1939_ASSERT_MODE_NONE 0U
#define J1939_ASSERT_MODE_RETURN 1U
#define J1939_ASSERT_MODE_LOOP 2U

#ifndef J1939_ASSERT_MODE
#define J1939_ASSERT_MODE J1939_ASSERT_MODE_RETURN
#endif

/* 第 2 节：可由调用方调整的默认值。 */

/// @brief 为单个传输协议载荷缓冲区预留的最大字节数。
/// @details 每个缓冲槽位占用同等数量的 RAM 字节。每个 j1939 实例的
///          RAM 占用约为 J1939_TP_BUFFER_SIZE * J1939_BUFFER_POOL_SIZE。
#ifndef J1939_TP_BUFFER_SIZE
#define J1939_TP_BUFFER_SIZE 1785U
#endif

/// @brief RX/TX 共用的传输协议会话缓冲池大小。
#ifndef J1939_BUFFER_POOL_SIZE
#define J1939_BUFFER_POOL_SIZE 2U
#endif

/* 第 3 节：编译期校验。 */

#if (J1939_TP_BUFFER_SIZE < 9U) || (J1939_TP_BUFFER_SIZE > 1785U)
#error "J1939_TP_BUFFER_SIZE must be in the range 9..1785"
#endif

#if J1939_BUFFER_POOL_SIZE == 0U
#error "J1939_BUFFER_POOL_SIZE must be greater than 0"
#endif

/* 第 4 节：断言宏的实现。 */

#if J1939_ASSERT_MODE == J1939_ASSERT_MODE_LOOP
#define J1939_ASSERT(cond, err) \
    do                          \
    {                           \
        if (!(cond))            \
        {                       \
            while (1)           \
            {                   \
                ;               \
            }                   \
        }                       \
    } while (0)
#elif J1939_ASSERT_MODE == J1939_ASSERT_MODE_RETURN
#define J1939_ASSERT(cond, err) \
    do                          \
    {                           \
        if (!(cond))            \
        {                       \
            return (err);       \
        }                       \
    } while (0)
#elif J1939_ASSERT_MODE == J1939_ASSERT_MODE_NONE
#define J1939_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported J1939_ASSERT_MODE"
#endif

#endif /* _J1939_CONFIG_H_ */
