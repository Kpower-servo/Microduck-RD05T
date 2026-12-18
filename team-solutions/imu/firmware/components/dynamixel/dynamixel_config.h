#ifndef _DYNAMIXEL_CONFIG_H_
#define _DYNAMIXEL_CONFIG_H_

/* 第 1 节：断言模式常量与默认值。 */

#define DYNAMIXEL_ASSERT_MODE_NONE 0U
#define DYNAMIXEL_ASSERT_MODE_RETURN 1U
#define DYNAMIXEL_ASSERT_MODE_LOOP 2U

#ifndef DYNAMIXEL_ASSERT_MODE
#define DYNAMIXEL_ASSERT_MODE DYNAMIXEL_ASSERT_MODE_RETURN
#endif

/* 第 2 节：调用方可调的默认值。 */

#ifndef DYNAMIXEL_BUFFER_SIZE
#define DYNAMIXEL_BUFFER_SIZE 256U
#endif

/* 广播应答调度策略；参见 dynamixel.md。 */

/// @brief 相邻广播 Ping 应答时隙之间的最小间隔，单位为微秒。
/// @details 当 `config.baud` 非零时，实现取本保护间隔与 8N1 下固定 14 字节 Ping
///          Status 帧线时间两者中的较大者。Sync/Bulk 应答遵循请求列表顺序，
///          不使用基于波特率的间隔。
///          使用默认的 3000 us 保护间隔时，波特率仅在低于 46667 bps 时才影响间隔。
///          ID 0 排在 ID 252 之后。
#ifndef DYNAMIXEL_GUARD_US
#define DYNAMIXEL_GUARD_US 3000U
#endif

/// @brief 本从机的默认 Return Delay Time，单位为微秒。
/// @details 与 DYNAMIXEL 出厂默认值 Return Delay Time = 250（每单位 2 us）一致。
#ifndef DYNAMIXEL_RETURN_DELAY_US
#define DYNAMIXEL_RETURN_DELAY_US 500U
#endif

/// @brief 分阶段 Return Delay Time 或 Ping 回退的上限，单位为微秒。
/// @details 最终延迟在写入 32 位待定计数器之前会被截断到该上限。
#ifndef DYNAMIXEL_BACKOFF_MAX_US
#define DYNAMIXEL_BACKOFF_MAX_US 4500000U
#endif

/* 第 3 节：编译期范围校验。 */

#if DYNAMIXEL_BUFFER_SIZE < 11U
#error "DYNAMIXEL_BUFFER_SIZE must be at least 11 (minimum status packet: 4-byte header + ID + 2-byte length + instruction + error + 2-byte CRC16)"
#endif

#if DYNAMIXEL_BUFFER_SIZE > 65542U
#error "DYNAMIXEL_BUFFER_SIZE exceeds the largest wire packet (7-byte fixed prefix + 16-bit length field maximum 65535)"
#endif

#if DYNAMIXEL_BACKOFF_MAX_US < DYNAMIXEL_GUARD_US
#error "DYNAMIXEL_BACKOFF_MAX_US must be at least DYNAMIXEL_GUARD_US"
#endif

/* 上限值加上其最大自增量后必须仍能存放在 32 位计数器内。 */
#if (DYNAMIXEL_BACKOFF_MAX_US > (0xFFFFFFFFU / 2U))
#error "DYNAMIXEL_BACKOFF_MAX_US must leave headroom in the 32-bit pending counter"
#endif

/* 第 4 节：断言宏实现。 */

#if DYNAMIXEL_ASSERT_MODE == DYNAMIXEL_ASSERT_MODE_LOOP
#define DYNAMIXEL_ASSERT(cond, err) \
    do                              \
    {                               \
        if (!(cond))                \
        {                           \
            while (1)               \
            {                       \
                ;                   \
            }                       \
        }                           \
    } while (0)
#elif DYNAMIXEL_ASSERT_MODE == DYNAMIXEL_ASSERT_MODE_RETURN
#define DYNAMIXEL_ASSERT(cond, err) \
    do                              \
    {                               \
        if (!(cond))                \
        {                           \
            return (err);           \
        }                           \
    } while (0)
#elif DYNAMIXEL_ASSERT_MODE == DYNAMIXEL_ASSERT_MODE_NONE
#define DYNAMIXEL_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported DYNAMIXEL_ASSERT_MODE"
#endif

#endif /* _DYNAMIXEL_CONFIG_H_ */
