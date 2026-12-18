/// @file  test_main.c
/// @brief base 组件 SIL 测试。
#include <stdio.h>
#include "compat.h"
#include "base.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while(0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

/*==========================================================================
 * 字节序
 *==========================================================================*/
/// @brief 验证 CPU、大端和小端之间的往返转换。
static bool test_byte_order(void)
{
    uint16_t v16 = 0x1234;
    uint32_t v32 = 0x12345678;
    uint64_t v64 = 0x0102030405060708ULL;

    ASSERT(BE16_TO_CPU(CPU_TO_BE16(v16)) == v16, "BE16 roundtrip");
    ASSERT(LE16_TO_CPU(CPU_TO_LE16(v16)) == v16, "LE16 roundtrip");
    ASSERT(BE32_TO_CPU(CPU_TO_BE32(v32)) == v32, "BE32 roundtrip");
    ASSERT(LE32_TO_CPU(CPU_TO_LE32(v32)) == v32, "LE32 roundtrip");
    ASSERT(BE64_TO_CPU(CPU_TO_BE64(v64)) == v64, "BE64 roundtrip");
    ASSERT(LE64_TO_CPU(CPU_TO_LE64(v64)) == v64, "LE64 roundtrip");

    PASS("byte_order");
    return true;
}

/// @brief 验证字节交换向量及其自反性。
static bool test_bswap(void)
{
    ASSERT(BASE_BSWAP16(0x1234) == 0x3412, "BSWAP16");
    ASSERT(BASE_BSWAP32(0x12345678) == 0x78563412, "BSWAP32");
    ASSERT(BASE_BSWAP64(0x0102030405060708ULL) == 0x0807060504030201ULL, "BSWAP64");
    ASSERT(BASE_BSWAP16(BASE_BSWAP16(0x1234)) == 0x1234, "BSWAP16 double");
    ASSERT(BASE_BSWAP32(BASE_BSWAP32(0x12345678)) == 0x12345678, "BSWAP32 double");
    ASSERT(BASE_BSWAP64(BASE_BSWAP64(0x0102030405060708ULL)) == 0x0102030405060708ULL, "BSWAP64 double");

    PASS("bswap");
    return true;
}

/*==========================================================================
 * U8 位域
 *==========================================================================*/
/// @brief 验证 8 位位域的典型提取与替换。
static bool test_field_u8(void)
{
    uint8_t val = 0xAB;
    ASSERT(U8_GET_FIELD(val, 0, 4) == 0x0A, "hi4");
    ASSERT(U8_GET_FIELD(val, 4, 4) == 0x0B, "lo4");
    ASSERT(U8_GET_FIELD(val, 0, 1) == 1, "bit7");
    ASSERT(U8_GET_FIELD(val, 7, 1) == 1, "bit0");

    uint8_t out = 0x00;
    U8_SET_FIELD(out, 0, 4, 0x0A);
    ASSERT(out == 0xA0, "set hi4");
    out = 0x00;
    U8_SET_FIELD(out, 4, 4, 0x0B);
    ASSERT(out == 0x0B, "set lo4");

    out = 0xFF;
    U8_SET_FIELD(out, 0, 4, 0x00);
    ASSERT(out == 0x0F, "overwrite hi4");

    PASS("field_u8");
    return true;
}

/// @brief 验证 8 位容器的每个位位置以及整个字节。
static bool test_field_u8_all_bits(void)
{
    for (uint8_t bit = 0; bit < 8; bit++)
    {
        uint8_t v = 0;
        U8_SET_FIELD(v, bit, 1, 1);
        ASSERT(U8_GET_FIELD(v, bit, 1) == 1, "single bit set/get");

        U8_SET_FIELD(v, bit, 1, 0);
        ASSERT(U8_GET_FIELD(v, bit, 1) == 0, "single bit clear/get");
    }

    uint8_t v = 0;
    U8_SET_FIELD(v, 0, 8, 0xFF);
    ASSERT(v == 0xFF, "full byte set");
    U8_SET_FIELD(v, 0, 8, 0x00);
    ASSERT(v == 0x00, "full byte clear");

    PASS("field_u8_all_bits");
    return true;
}

/*==========================================================================
 * U16 位域
 *==========================================================================*/
/// @brief 验证 16 位内存顺序位域的典型场景。
static bool test_field_u16(void)
{
    uint16_t out = 0;
    U16_SET_FIELD(out, 0, 8, 0xAB);
    U16_SET_FIELD(out, 8, 8, 0xCD);
    ASSERT(U16_GET_FIELD(out, 0, 8) == 0xAB, "U16 hi get");
    ASSERT(U16_GET_FIELD(out, 8, 8) == 0xCD, "U16 lo get");

    out = 0xFFFF;
    U16_SET_FIELD(out, 0, 8, 0x00);
    ASSERT(U16_GET_FIELD(out, 0, 8) == 0x00, "U16 overwrite");

    PASS("field_u16");
    return true;
}

/// @brief 验证 16 位容器两个字节位置上的全部字节取值。
static bool test_field_u16_roundtrip(void)
{
    for (uint16_t val = 0; val < 256; val++)
    {
        uint16_t out = 0;
        U16_SET_FIELD(out, 0, 8, val);
        U16_SET_FIELD(out, 8, 8, val);
        ASSERT(U16_GET_FIELD(out, 0, 8) == val, "U16 roundtrip hi");
        ASSERT(U16_GET_FIELD(out, 8, 8) == val, "U16 roundtrip lo");
    }

    PASS("field_u16_roundtrip");
    return true;
}

/*==========================================================================
 * U32 位域
 *==========================================================================*/
/// @brief 验证 32 位位域容器中的所有字节位置。
static bool test_field_u32(void)
{
    uint32_t out = 0;
    U32_SET_FIELD(out, 0, 8, 0x12);
    U32_SET_FIELD(out, 8, 8, 0x34);
    U32_SET_FIELD(out, 16, 8, 0x56);
    U32_SET_FIELD(out, 24, 8, 0x78);
    ASSERT(U32_GET_FIELD(out, 0, 8) == 0x12, "U32 b0");
    ASSERT(U32_GET_FIELD(out, 8, 8) == 0x34, "U32 b1");
    ASSERT(U32_GET_FIELD(out, 16, 8) == 0x56, "U32 b2");
    ASSERT(U32_GET_FIELD(out, 24, 8) == 0x78, "U32 b3");

    PASS("field_u32");
    return true;
}

/*==========================================================================
 * U64 位域
 *==========================================================================*/
/// @brief 验证 64 位位域容器的首字节与末字节。
static bool test_field_u64(void)
{
    uint64_t out = 0;
    U64_SET_FIELD(out, 0, 8, 0x01);
    U64_SET_FIELD(out, 56, 8, 0xFF);
    ASSERT(U64_GET_FIELD(out, 0, 8) == 0x01, "U64 b0");
    ASSERT(U64_GET_FIELD(out, 56, 8) == 0xFF, "U64 b7");

    PASS("field_u64");
    return true;
}

/*==========================================================================
 * ABS/MIN/MAX
 *==========================================================================*/
/// @brief 穷举有符号 16 位可表示的绝对值范围。
static bool test_abs(void)
{
    for (int32_t value = -(int32_t)INT16_MAX;
         value <= (int32_t)INT16_MAX; value++)
    {
        const int32_t result = BASE_ABS(value);

        ASSERT(result >= 0, "ABS result is nonnegative");
        ASSERT(((value < 0) && ((result + value) == 0)) ||
                   ((value >= 0) && (result == value)),
               "ABS exhaustive signed 16-bit result");
    }
    ASSERT(BASE_ABS(INT32_MAX) == INT32_MAX, "ABS INT32_MAX");
    ASSERT(BASE_ABS(-INT32_MAX) == INT32_MAX, "ABS negative INT32_MAX");
    ASSERT(BASE_ABS(INT64_MAX) == INT64_MAX, "ABS INT64_MAX");
    ASSERT(BASE_ABS(-INT64_MAX) == INT64_MAX, "ABS negative INT64_MAX");
    ASSERT(ABS(-123) == 123, "ABS compatibility alias");

    PASS("abs");
    return true;
}

/// @brief 验证有符号最小值与最大值的选取。
static bool test_min_max(void)
{
    ASSERT(BASE_MIN(1, 2) == 1, "MIN(1,2)");
    ASSERT(BASE_MIN(2, 1) == 1, "MIN(2,1)");
    ASSERT(BASE_MIN(5, 5) == 5, "MIN(5,5)");
    ASSERT(BASE_MAX(1, 2) == 2, "MAX(1,2)");
    ASSERT(BASE_MAX(2, 1) == 2, "MAX(2,1)");
    ASSERT(BASE_MAX(5, 5) == 5, "MAX(5,5)");
    ASSERT(BASE_MIN(-1, 1) == -1, "MIN(-1,1)");
    ASSERT(BASE_MAX(-1, 1) == 1, "MAX(-1,1)");

    PASS("min_max");
    return true;
}

/// @brief 穷举全部有效的 8 位取值、位域范围与替换字节。
static bool test_field_u8_exhaustive(void)
{
    static const uint16_t powers_of_two[9] = {
        1U, 2U, 4U, 8U, 16U, 32U, 64U, 128U, 256U};

    for (uint32_t value = 0U; value <= UINT8_MAX; value++)
    {
        for (uint32_t offset = 0U; offset < 8U; offset++)
        {
            for (uint32_t width = 1U; width <= (8U - offset); width++)
            {
                const uint32_t scale =
                    powers_of_two[8U - offset - width];
                const uint32_t expected =
                    (value / scale) % powers_of_two[width];

                ASSERT(U8_GET_FIELD((uint8_t)value, offset, width) == expected,
                       "U8_GET_FIELD exhaustive extraction");

                for (uint32_t field = 0U; field <= UINT8_MAX; field++)
                {
                    uint8_t actual = (uint8_t)value;
                    const uint32_t expected_set =
                        value - (expected * scale) +
                        ((field % powers_of_two[width]) * scale);

                    U8_SET_FIELD(actual, offset, width, field);
                    ASSERT(actual == (uint8_t)expected_set,
                           "U8_SET_FIELD exhaustive replacement");
                }
            }
        }
    }

    PASS("field_u8_exhaustive");
    return true;
}

/*==========================================================================
 * 边界：全零与全一
 *==========================================================================*/
/// @brief 验证整宽度的全零位域与全一位域。
static bool test_field_boundary(void)
{
    uint8_t v8 = 0xFF;
    ASSERT(U8_GET_FIELD(v8, 0, 8) == 0xFF, "all ones");
    v8 = 0x00;
    ASSERT(U8_GET_FIELD(v8, 0, 8) == 0x00, "all zeros");

    uint16_t v16 = 0xFFFF;
    ASSERT(U16_GET_FIELD(v16, 0, 16) == 0xFFFFU, "U16 all ones");
    v16 = 0;
    ASSERT(U16_GET_FIELD(v16, 0, 16) == 0, "U16 all zeros");

    PASS("field_boundary");
    return true;
}

/// @brief 验证位域宏在已声明的 packed 协议成员上正常工作。
static bool test_packed_field_setters(void)
{
#pragma pack(push, 1)
    struct
    {
        uint8_t prefix;
        uint16_t value16;
        uint32_t value32;
        uint64_t value64;
        uint8_t suffix;
    } packed = {
        .prefix = 0xA5U,
        .value16 = 0U,
        .value32 = 0U,
        .value64 = 0U,
        .suffix = 0x5AU,
    };
#pragma pack(pop)

    U16_SET_FIELD(packed.value16, 0U, 8U, 0x12U);
    U16_SET_FIELD(packed.value16, 8U, 8U, 0x34U);
    U32_SET_FIELD(packed.value32, 0U, 16U, 0x5678U);
    U32_SET_FIELD(packed.value32, 16U, 16U, 0x9ABCU);
    U64_SET_FIELD(packed.value64, 0U, 32U, 0x01234567UL);
    U64_SET_FIELD(packed.value64, 32U, 32U, 0x89ABCDEFUL);

    ASSERT(U16_GET_FIELD(packed.value16, 0U, 16U) == 0x1234U,
           "packed u16 field setter");
    ASSERT(U32_GET_FIELD(packed.value32, 0U, 32U) == 0x56789ABCUL,
           "packed u32 field setter");
    ASSERT(U64_GET_FIELD(packed.value64, 0U, 64U) ==
               0x0123456789ABCDEFULL,
           "packed u64 field setter");
    ASSERT((packed.prefix == 0xA5U) && (packed.suffix == 0x5AU),
           "packed field setters preserve adjacent bytes");

    PASS("packed_field_setters");
    return true;
}

/// @brief 穷举 16 位 fallback 实现，并验证更宽位宽的 fallback 向量。
static bool test_bswap_fallback(void)
{
    for (uint32_t value = 0U; value <= UINT16_MAX; value++)
    {
        const uint16_t input = (uint16_t)value;
        const uint16_t expected =
            (uint16_t)(((value % 256U) * 256U) + (value / 256U));

        ASSERT(base_bswap16(input) == expected,
               "direct bswap16 exhaustive");
        ASSERT(BASE_BSWAP16(input) == expected,
               "BSWAP16 exhaustive");
    }
    ASSERT(base_bswap32(0x12345678UL) == 0x78563412UL, "direct bswap32");
    ASSERT(base_bswap64(0x0102030405060708ULL) ==
           0x0807060504030201ULL, "direct bswap64");
    PASS("bswap_fallback");
    return true;
}

/*==========================================================================
 * 测试注册
 *==========================================================================*/
static const test_t tests[] = {
    {"byte_order",        test_byte_order},
    {"bswap",             test_bswap},
    {"field_u8",          test_field_u8},
    {"field_u8_all_bits", test_field_u8_all_bits},
    {"field_u16",         test_field_u16},
    {"field_u16_roundtrip", test_field_u16_roundtrip},
    {"field_u32",         test_field_u32},
    {"field_u64",         test_field_u64},
    {"abs",               test_abs},
    {"min_max",           test_min_max},
    {"field_u8_exhaustive", test_field_u8_exhaustive},
    {"field_boundary",    test_field_boundary},
    {"packed_field_setters", test_packed_field_setters},
    {"bswap_fallback",    test_bswap_fallback},
};

/// @brief 运行全部 base SIL 测试并返回失败状态。
int main(void)
{
    uint32_t pass = 0, fail = 0, total = sizeof(tests) / sizeof(tests[0]);
    printf("=== base SIL Tests ===\n");
    for (uint32_t i = 0; i < total; i++)
    {
        printf("  [%lu/%lu] %s ... ", (unsigned long)(i+1), (unsigned long)total, tests[i].name);
        fflush(stdout);
        if (tests[i].fn()) pass++; else fail++;
    }
    printf("\n=== %lu/%lu passed", (unsigned long)pass, (unsigned long)total);
    if (fail) printf(", %lu FAILED", (unsigned long)fail);
    printf(" ===\n");
    return fail ? 1 : 0;
}
