/// @file  base.h
/// @brief 基础工具宏与字节序辅助函数。
#ifndef _BASE_H_
#define _BASE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 反转 16 位值的字节序。
/// @param value [in] 输入值。
/// @return 字节序反转后的值。
static inline uint16_t base_bswap16(uint16_t value)
{
    return (uint16_t)(((value & 0x00FFU) << 8U) |
                      ((value & 0xFF00U) >> 8U));
}

/// @brief 反转 32 位值的字节序。
/// @param value [in] 输入值。
/// @return 字节序反转后的值。
static inline uint32_t base_bswap32(uint32_t value)
{
    return ((value & 0x000000FFUL) << 24U) |
           ((value & 0x0000FF00UL) << 8U) |
           ((value & 0x00FF0000UL) >> 8U) |
           ((value & 0xFF000000UL) >> 24U);
}

/// @brief 反转 64 位值的字节序。
/// @param value [in] 输入值。
/// @return 字节序反转后的值。
static inline uint64_t base_bswap64(uint64_t value)
{
    return ((value & 0x00000000000000FFULL) << 56U) |
           ((value & 0x000000000000FF00ULL) << 40U) |
           ((value & 0x0000000000FF0000ULL) << 24U) |
           ((value & 0x00000000FF000000ULL) << 8U) |
           ((value & 0x000000FF00000000ULL) >> 8U) |
           ((value & 0x0000FF0000000000ULL) >> 24U) |
           ((value & 0x00FF000000000000ULL) >> 40U) |
           ((value & 0xFF00000000000000ULL) >> 56U);
}

#if defined(__has_builtin)
#if __has_builtin(__builtin_bswap16)
#define BASE_BSWAP16(a) __builtin_bswap16((uint16_t)(a))
#endif
#if __has_builtin(__builtin_bswap32)
#define BASE_BSWAP32(a) __builtin_bswap32((uint32_t)(a))
#endif
#if __has_builtin(__builtin_bswap64)
#define BASE_BSWAP64(a) __builtin_bswap64((uint64_t)(a))
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define BASE_BSWAP16(a) __builtin_bswap16((uint16_t)(a))
#define BASE_BSWAP32(a) __builtin_bswap32((uint32_t)(a))
#define BASE_BSWAP64(a) __builtin_bswap64((uint64_t)(a))
#endif

#ifndef BASE_BSWAP16
#define BASE_BSWAP16(a) base_bswap16((uint16_t)(a))
#endif
#ifndef BASE_BSWAP32
#define BASE_BSWAP32(a) base_bswap32((uint32_t)(a))
#endif
#ifndef BASE_BSWAP64
#define BASE_BSWAP64(a) base_bswap64((uint64_t)(a))
#endif

#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#define CPU_TO_BE16(a) BASE_BSWAP16(a)
#define CPU_TO_BE32(a) BASE_BSWAP32(a)
#define CPU_TO_BE64(a) BASE_BSWAP64(a)
#define BE16_TO_CPU(a) BASE_BSWAP16(a)
#define BE32_TO_CPU(a) BASE_BSWAP32(a)
#define BE64_TO_CPU(a) BASE_BSWAP64(a)
#define CPU_TO_LE16(a) ((uint16_t)(a))
#define CPU_TO_LE32(a) ((uint32_t)(a))
#define CPU_TO_LE64(a) ((uint64_t)(a))
#define LE16_TO_CPU(a) ((uint16_t)(a))
#define LE32_TO_CPU(a) ((uint32_t)(a))
#define LE64_TO_CPU(a) ((uint64_t)(a))
#elif defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#define CPU_TO_BE16(a) ((uint16_t)(a))
#define CPU_TO_BE32(a) ((uint32_t)(a))
#define CPU_TO_BE64(a) ((uint64_t)(a))
#define BE16_TO_CPU(a) ((uint16_t)(a))
#define BE32_TO_CPU(a) ((uint32_t)(a))
#define BE64_TO_CPU(a) ((uint64_t)(a))
#define CPU_TO_LE16(a) BASE_BSWAP16(a)
#define CPU_TO_LE32(a) BASE_BSWAP32(a)
#define CPU_TO_LE64(a) BASE_BSWAP64(a)
#define LE16_TO_CPU(a) BASE_BSWAP16(a)
#define LE32_TO_CPU(a) BASE_BSWAP32(a)
#define LE64_TO_CPU(a) BASE_BSWAP64(a)
#else
#error "Unsupported byte order"
#endif

/// @brief 位域按 byte[0] 的 bit 7..0 编号，然后是 byte[1] 的 bit 7..0，依此类推。
/// 多字节 U* 宏在 CPU 字节序与内存字节序之间转换左值。
/// 仅含数值的协议标识符在访问位域前先转换为大端视图。
#define U8_GET_FIELD(value, offset, width)                                    \
    ((uint8_t)(((uint8_t)(value) >>                                           \
                (8U - (uint32_t)(offset) - (uint32_t)(width))) &              \
               (uint8_t)(UINT8_MAX >> (8U - (uint32_t)(width)))))
#define U16_GET_FIELD(value, offset, width)                                   \
    ((uint16_t)((CPU_TO_BE16((uint16_t)(value)) >>                            \
                 (16U - (uint32_t)(offset) - (uint32_t)(width))) &            \
                (uint16_t)(UINT16_MAX >> (16U - (uint32_t)(width)))))
#define U32_GET_FIELD(value, offset, width)                                   \
    ((uint32_t)((CPU_TO_BE32((uint32_t)(value)) >>                            \
                 (32U - (uint32_t)(offset) - (uint32_t)(width))) &            \
                (uint32_t)(UINT32_MAX >> (32U - (uint32_t)(width)))))
#define U64_GET_FIELD(value, offset, width)                                   \
    ((uint64_t)((CPU_TO_BE64((uint64_t)(value)) >>                            \
                 (64U - (uint32_t)(offset) - (uint32_t)(width))) &            \
                (UINT64_MAX >> (64U - (uint32_t)(width)))))

#define U8_SET_FIELD(value, offset, width, field)                             \
    ((value) = (uint8_t)(                                                     \
        ((uint8_t)(value) &                                                   \
         (uint8_t)~((uint8_t)(UINT8_MAX >> (8U - (uint32_t)(width))) <<       \
                    (8U - (uint32_t)(offset) - (uint32_t)(width)))) |         \
        (((uint8_t)(field) &                                                  \
          (uint8_t)(UINT8_MAX >> (8U - (uint32_t)(width)))) <<                \
         (8U - (uint32_t)(offset) - (uint32_t)(width)))))
#define U16_SET_FIELD(value, offset, width, field)                            \
    ((value) = BE16_TO_CPU((uint16_t)(                                        \
        (CPU_TO_BE16((uint16_t)(value)) &                                    \
         (uint16_t)~((uint16_t)(UINT16_MAX >>                                \
                                (16U - (uint32_t)(width))) <<                 \
                     (16U - (uint32_t)(offset) - (uint32_t)(width)))) |       \
        (((uint16_t)(field) &                                                 \
          (uint16_t)(UINT16_MAX >> (16U - (uint32_t)(width)))) <<             \
         (16U - (uint32_t)(offset) - (uint32_t)(width))))))
#define U32_SET_FIELD(value, offset, width, field)                            \
    ((value) = BE32_TO_CPU((uint32_t)(                                        \
        (CPU_TO_BE32((uint32_t)(value)) &                                    \
         (uint32_t)~((uint32_t)(UINT32_MAX >>                                \
                                (32U - (uint32_t)(width))) <<                 \
                     (32U - (uint32_t)(offset) - (uint32_t)(width)))) |       \
        (((uint32_t)(field) &                                                 \
          (uint32_t)(UINT32_MAX >> (32U - (uint32_t)(width)))) <<             \
         (32U - (uint32_t)(offset) - (uint32_t)(width))))))
#define U64_SET_FIELD(value, offset, width, field)                            \
    ((value) = BE64_TO_CPU((uint64_t)(                                        \
        (CPU_TO_BE64((uint64_t)(value)) &                                    \
         ~((UINT64_MAX >> (64U - (uint32_t)(width))) <<                      \
           (64U - (uint32_t)(offset) - (uint32_t)(width)))) |                \
        (((uint64_t)(field) &                                                 \
          (UINT64_MAX >> (64U - (uint32_t)(width)))) <<                      \
         (64U - (uint32_t)(offset) - (uint32_t)(width))))))

/* 从 __DATE__/__TIME__ 中提取的构建时间戳字段。 */
#define FW_BUILD__YEAR                                                       \
    ((uint64_t)(((__DATE__[7] - '0') * 1000) + ((__DATE__[8] - '0') * 100) + \
                ((__DATE__[9] - '0') * 10) + (__DATE__[10] - '0')))

#define FW_BUILD__MONTH                                                                 \
    ((uint32_t)((__DATE__[0] == 'J' && __DATE__[1] == 'a' && __DATE__[2] == 'n')   ? 1  \
                : (__DATE__[0] == 'F' && __DATE__[1] == 'e' && __DATE__[2] == 'b') ? 2  \
                : (__DATE__[0] == 'M' && __DATE__[1] == 'a' && __DATE__[2] == 'r') ? 3  \
                : (__DATE__[0] == 'A' && __DATE__[1] == 'p' && __DATE__[2] == 'r') ? 4  \
                : (__DATE__[0] == 'M' && __DATE__[1] == 'a' && __DATE__[2] == 'y') ? 5  \
                : (__DATE__[0] == 'J' && __DATE__[1] == 'u' && __DATE__[2] == 'n') ? 6  \
                : (__DATE__[0] == 'J' && __DATE__[1] == 'u' && __DATE__[2] == 'l') ? 7  \
                : (__DATE__[0] == 'A' && __DATE__[1] == 'u' && __DATE__[2] == 'g') ? 8  \
                : (__DATE__[0] == 'S' && __DATE__[1] == 'e' && __DATE__[2] == 'p') ? 9  \
                : (__DATE__[0] == 'O' && __DATE__[1] == 'c' && __DATE__[2] == 't') ? 10 \
                : (__DATE__[0] == 'N' && __DATE__[1] == 'o' && __DATE__[2] == 'v') ? 11 \
                                                                                   : 12))

#define FW_BUILD__DAY \
    ((uint64_t)((((__DATE__[4] == ' ') ? '0' : __DATE__[4]) - '0') * 10 + (__DATE__[5] - '0')))

#define FW_BUILD__HOUR ((uint64_t)(((__TIME__[0] - '0') * 10) + (__TIME__[1] - '0')))
#define FW_BUILD__MINUTE ((uint64_t)(((__TIME__[3] - '0') * 10) + (__TIME__[4] - '0')))
#define FW_BUILD__SECOND ((uint64_t)(((__TIME__[6] - '0') * 10) + (__TIME__[7] - '0')))

/* 编码为 YYYYMMDDHHMMSS，由调用方拆分为 4 个 16 位寄存器。 */
#define FW_BUILD_VERSION                                   \
    ((uint64_t)(FW_BUILD__YEAR * 10000000000ULL +          \
                (uint64_t)FW_BUILD__MONTH * 100000000ULL + \
                FW_BUILD__DAY * 1000000ULL +               \
                FW_BUILD__HOUR * 10000ULL +                \
                FW_BUILD__MINUTE * 100ULL +                \
                FW_BUILD__SECOND))

/* 使用前先把带副作用的操作数保存到调用方栈变量中。 */
#define BASE_ABS(a) (((a) < 0) ? -(a) : (a))
#define BASE_MIN(a, b) (((a) < (b)) ? (a) : (b))
#define BASE_MAX(a, b) (((a) > (b)) ? (a) : (b))

#ifndef ABS
#define ABS(a) BASE_ABS(a)
#endif

#ifndef MIN
#define MIN(a, b) BASE_MIN(a, b)
#endif

#ifndef MAX
#define MAX(a, b) BASE_MAX(a, b)
#endif

#ifdef __cplusplus
}
#endif

#endif /* _BASE_H_ */
