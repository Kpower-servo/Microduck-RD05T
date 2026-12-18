#ifndef _MODBUS_CONFIG_H_
#define _MODBUS_CONFIG_H_

#define MODBUS_ASSERT_MODE_NONE 0U
#define MODBUS_ASSERT_MODE_RETURN 1U
#define MODBUS_ASSERT_MODE_LOOP 2U

#ifndef MODBUS_ASSERT_MODE
#define MODBUS_ASSERT_MODE MODBUS_ASSERT_MODE_RETURN
#endif

/// @brief 为单个 Modbus RTU 帧缓冲区预留的最大字节数。
#ifndef MODBUS_RTU_BUFFER_SIZE
#define MODBUS_RTU_BUFFER_SIZE 264U
#endif

/// @brief Modbus TCP 的最大 MBAP+PDU 帧长度。
/// @details MBAP 头 (7) + 最大 PDU (253) = 260 字节。
#ifndef MODBUS_TCP_BUFFER_SIZE
#define MODBUS_TCP_BUFFER_SIZE 260U
#endif

#if (MODBUS_RTU_BUFFER_SIZE < 8U) || (MODBUS_RTU_BUFFER_SIZE > 65535U)
#error "MODBUS_RTU_BUFFER_SIZE must be in the range 8..65535"
#endif

#if (MODBUS_TCP_BUFFER_SIZE < 12U) || (MODBUS_TCP_BUFFER_SIZE > 260U)
#error "MODBUS_TCP_BUFFER_SIZE must be in the range 12..260"
#endif

#if MODBUS_ASSERT_MODE == MODBUS_ASSERT_MODE_LOOP
#define MODBUS_ASSERT(cond, err) \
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
#elif MODBUS_ASSERT_MODE == MODBUS_ASSERT_MODE_RETURN
#define MODBUS_ASSERT(cond, err) \
    do                           \
    {                            \
        if (!(cond))             \
        {                        \
            return (err);        \
        }                        \
    } while (0)
#elif MODBUS_ASSERT_MODE == MODBUS_ASSERT_MODE_NONE
#define MODBUS_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported MODBUS_ASSERT_MODE"
#endif

#endif /* _MODBUS_CONFIG_H_ */
