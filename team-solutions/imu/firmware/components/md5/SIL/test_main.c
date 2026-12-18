/// @file  test_main.c
/// @brief md5 组件 SIL 测试。
#include <stdio.h>
#include <string.h>
#include "compat.h"
#include "md5.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while(0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

/// @brief 将一份输入与独立的摘要向量比对。
/// @param data [in] 待哈希的输入字节。
/// @param len  输入长度，单位为字节。
/// @param expected [in] 期望的 16 字节 MD5 摘要。
/// @return 计算所得摘要与期望值一致时返回 true。
static bool _digest_matches(const void *data, size_t len,
                            const uint8_t expected[16])
{
    uint8_t actual[16];

    return (md5(actual, data, len) == 0) &&
           (memcmp(actual, expected, sizeof(actual)) == 0);
}

/*==========================================================================
 * RFC 1321 标准向量
 *==========================================================================*/
/// @brief 验证空字符串的 RFC 1321 测试向量。
static bool test_empty_compliance(void)
{
    uint8_t d[16];
    ASSERT(md5(d, NULL, 0) == 0, "empty ok");
    uint8_t exp[] = {0xd4,0x1d,0x8c,0xd9,0x8f,0x00,0xb2,0x04,
                     0xe9,0x80,0x09,0x98,0xec,0xf8,0x42,0x7e};
    ASSERT(memcmp(d, exp, 16) == 0, "RFC empty");
    PASS("empty_compliance");
    return true;
}

/// @brief 验证三字符的 RFC 1321 测试向量。
static bool test_abc_compliance(void)
{
    uint8_t d[16];
    ASSERT(md5(d, "abc", 3) == 0, "abc ok");
    uint8_t exp[] = {0x90,0x01,0x50,0x98,0x3c,0xd2,0x4f,0xb0,
                     0xd6,0x96,0x3f,0x7d,0x28,0xe1,0x7f,0x72};
    ASSERT(memcmp(d, exp, 16) == 0, "RFC abc");
    PASS("abc_compliance");
    return true;
}

/// @brief 验证字母表的 RFC 1321 测试向量。
static bool test_alphabet_compliance(void)
{
    uint8_t d[16];
    ASSERT(md5(d, "abcdefghijklmnopqrstuvwxyz", 26) == 0, "alpha ok");
    uint8_t exp[] = {0xc3,0xfc,0xd3,0xd7,0x61,0x92,0xe4,0x00,
                     0x7d,0xfb,0x49,0x6c,0xca,0x67,0xe1,0x3b};
    ASSERT(memcmp(d, exp, 16) == 0, "RFC alphabet");
    PASS("alphabet_compliance");
    return true;
}

/// @brief 覆盖 RFC 1321 中其余的校验向量。
static bool test_rfc_compliance(void)
{
    static const uint8_t a_digest[16] = {
        0x0CU,0xC1U,0x75U,0xB9U,0xC0U,0xF1U,0xB6U,0xA8U,
        0x31U,0xC3U,0x99U,0xE2U,0x69U,0x77U,0x26U,0x61U};
    static const uint8_t message_digest[16] = {
        0xF9U,0x6BU,0x69U,0x7DU,0x7CU,0xB7U,0x93U,0x8DU,
        0x52U,0x5AU,0x2FU,0x31U,0xAAU,0xF1U,0x61U,0xD0U};
    static const uint8_t alnum_digest[16] = {
        0xD1U,0x74U,0xABU,0x98U,0xD2U,0x77U,0xD9U,0xF5U,
        0xA5U,0x61U,0x1CU,0x2CU,0x9FU,0x41U,0x9DU,0x9FU};
    static const uint8_t digits_digest[16] = {
        0x57U,0xEDU,0xF4U,0xA2U,0x2BU,0xE3U,0xC9U,0x55U,
        0xACU,0x49U,0xDAU,0x2EU,0x21U,0x07U,0xB6U,0x7AU};
    static const char alnum[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    static const char digits[] =
        "123456789012345678901234567890123456789012345678901234567890"
        "12345678901234567890";

    ASSERT(_digest_matches("a", 1U, a_digest), "RFC vector a");
    ASSERT(_digest_matches("message digest", 14U, message_digest),
           "RFC vector message digest");
    ASSERT(_digest_matches(alnum, sizeof(alnum) - 1U, alnum_digest),
           "RFC vector alphanumeric");
    ASSERT(_digest_matches(digits, sizeof(digits) - 1U, digits_digest),
           "RFC vector numeric sequence");

    PASS("rfc_compliance");
    return true;
}

/*==========================================================================
 * 一致性
 *==========================================================================*/
/// @brief 验证 MD5 输出是确定的，且对输入变化敏感。
static bool test_consistency_integration(void)
{
    uint8_t d1[16], d2[16];
    const char *s = "test data for consistency";
    md5(d1, s, strlen(s));
    md5(d2, s, strlen(s));
    ASSERT(memcmp(d1, d2, 16) == 0, "same input same output");
    md5(d2, "different", 9);
    ASSERT(memcmp(d1, d2, 16) != 0, "different input different output");
    PASS("consistency_integration");
    return true;
}

/*==========================================================================
 * 边界
 *==========================================================================*/
/// @brief 验证单字节边界值产生互不相同的摘要。
static bool test_single_boundary(void)
{
    uint8_t d[16];
    uint8_t b = 0x00;
    ASSERT(md5(d, &b, 1) == 0, "single zero");
    b = 0xFF;
    uint8_t d2[16];
    ASSERT(md5(d2, &b, 1) == 0, "single FF");
    ASSERT(memcmp(d, d2, 16) != 0, "0x00 vs 0xFF different");
    PASS("single_boundary");
    return true;
}

/// @brief 验证 55 字节与 56 字节填充边界处的摘要。
static bool test_block_boundary(void)
{
    static const uint8_t digest55[16] = {
        0xE3U,0x8AU,0x93U,0xFFU,0xE0U,0x74U,0xA9U,0x9BU,
        0x3FU,0xEDU,0x47U,0xDFU,0xBEU,0x37U,0xDBU,0x21U};
    static const uint8_t digest56[16] = {
        0xA2U,0xF3U,0xE2U,0x02U,0x49U,0x31U,0xBDU,0x47U,
        0x05U,0x55U,0x00U,0x2AU,0xA5U,0xCCU,0xC0U,0x10U};
    uint8_t buf55[55], buf56[56];
    memset(buf55, 'A', 55);
    memset(buf56, 'A', 56);
    ASSERT(_digest_matches(buf55, sizeof(buf55), digest55),
           "55-byte padding boundary vector");
    ASSERT(_digest_matches(buf56, sizeof(buf56), digest56),
           "56-byte two-block padding vector");
    PASS("block_boundary");
    return true;
}

/// @brief 验证 RFC 1321 的一百万个 'a' 压力测试向量。
static bool test_million_stress(void)
{
    static const uint8_t expected[16] = {
        0x77U,0x07U,0xD6U,0xAEU,0x4EU,0x02U,0x7CU,0x70U,
        0xEEU,0xA2U,0xA9U,0x35U,0xC2U,0x29U,0x6FU,0x21U};
    static uint8_t data[1000000];

    (void)memset(data, 'a', sizeof(data));
    ASSERT(_digest_matches(data, sizeof(data), expected),
           "RFC million-a vector");
    PASS("million_stress");
    return true;
}

/// @brief 拒绝非法的必填输出指针与输入指针。
static bool test_null_error(void)
{
    uint8_t digest[16];

    ASSERT(md5(NULL, "a", 1U) == EINVAL, "NULL output rejected");
    ASSERT(md5(digest, NULL, 1U) == EINVAL,
           "NULL non-empty input rejected");
    ASSERT(md5(digest, NULL, 0U) == 0,
           "NULL empty input accepted");
    PASS("null_error");
    return true;
}

/// @brief 验证等长的全零缓冲区与全 0xFF 缓冲区摘要不同。
static bool test_large_boundary(void)
{
    uint8_t d1[16], d2[16];
    uint8_t zeros[1000], ones[1000];
    memset(zeros, 0, 1000);
    memset(ones, 0xFF, 1000);
    md5(d1, zeros, 1000);
    md5(d2, ones, 1000);
    ASSERT(memcmp(d1, d2, 16) != 0, "zeros vs ones");
    PASS("large_boundary");
    return true;
}

/// @brief 验证 100 字节中单个字节的差异会改变摘要。
static bool test_incremental_boundary(void)
{
    uint8_t d1[16], d2[16];
    char buf[100];
    memset(buf, 'X', 100);
    md5(d1, buf, 100);
    buf[99] = 'Y';
    md5(d2, buf, 100);
    ASSERT(memcmp(d1, d2, 16) != 0, "1 byte diff in 100");
    PASS("incremental_boundary");
    return true;
}

/// @brief 遍历至 4 KiB 的每一种输入长度，并配合输出哨兵使用。
static bool test_matrix_boundary(void)
{
    static uint8_t data[4096];
    uint8_t previous[16] = {0U};

    for (uint32_t i = 0U; i < sizeof(data); i++)
    {
        data[i] = (uint8_t)((i * 37U) + 11U);
    }
    for (uint32_t length = 0U; length <= sizeof(data); length++)
    {
        struct
        {
            uint8_t prefix[8];
            uint8_t digest[16];
            uint8_t suffix[8];
        } guarded = {
            .prefix = {0xA5U, 0xA5U, 0xA5U, 0xA5U,
                       0xA5U, 0xA5U, 0xA5U, 0xA5U},
            .suffix = {0x5AU, 0x5AU, 0x5AU, 0x5AU,
                       0x5AU, 0x5AU, 0x5AU, 0x5AU},
        };
        uint8_t repeated[16];

        ASSERT(md5(guarded.digest, data, length) == 0,
               "accept every tested input length");
        ASSERT(md5(repeated, data, length) == 0 &&
                   memcmp(guarded.digest, repeated, sizeof(repeated)) == 0,
               "digest is deterministic at every tested length");
        for (uint32_t i = 0U; i < sizeof(guarded.prefix); i++)
        {
            ASSERT(guarded.prefix[i] == 0xA5U && guarded.suffix[i] == 0x5AU,
                   "digest write remains within sixteen output bytes");
        }
        if (length > 0U)
        {
            ASSERT(memcmp(previous, guarded.digest, sizeof(previous)) != 0,
                   "adjacent deterministic test messages have distinct anchors");
        }
        (void)memcpy(previous, guarded.digest, sizeof(previous));
    }

    PASS("matrix_boundary");
    return true;
}

/*==========================================================================
 * 测试注册
 *==========================================================================*/
static const test_t tests[] = {
    {"empty_compliance",          test_empty_compliance},
    {"abc_compliance",            test_abc_compliance},
    {"alphabet_compliance",       test_alphabet_compliance},
    {"rfc_compliance",            test_rfc_compliance},
    {"consistency_integration",   test_consistency_integration},
    {"single_boundary",           test_single_boundary},
    {"block_boundary",            test_block_boundary},
    {"million_stress",            test_million_stress},
    {"null_error",                test_null_error},
    {"large_boundary",            test_large_boundary},
    {"incremental_boundary",      test_incremental_boundary},
    {"matrix_boundary",           test_matrix_boundary},
};

/// @brief 运行全部 MD5 SIL 用例。
int main(void)
{
    uint32_t pass = 0, fail = 0, total = sizeof(tests) / sizeof(tests[0]);
    printf("=== md5 SIL Tests ===\n");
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
