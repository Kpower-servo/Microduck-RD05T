/// @file  test_modbus_vectors.c
/// @brief 独立的 Modbus 线上向量 SIL 测试。
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "compat.h"
#include "modbus_rtu.h"

#define ASSERT(cond, msg) do { \
    if (!(cond)) { \
        printf("  FAIL: %s (line %d)\n", (msg), __LINE__); \
        return false; \
    } \
} while (0)

typedef bool (*test_fn)(void);
struct test_case
{
    const char *name;
    test_fn fn;
};

/// @brief 校验标准的 Modbus RTU CRC 请求向量。
/// @return 当独立的黄金 CRC 吻合时返回 true。
static bool test_crc_golden_vector(void)
{
    static const uint8_t request[] = {
        0x01U, 0x03U, 0x00U, 0x00U, 0x00U, 0x0AU,
    };

    ASSERT(modbus_crc(request, (uint16_t)sizeof(request)) == 0xCDC5U,
           "01 03 00 00 00 0A must append wire CRC C5 CD");
    printf("  PASS: crc_golden_vector\n");
    return true;
}

static const struct test_case tests[] = {
    {"crc_golden_vector", test_crc_golden_vector},
};

/// @brief 运行独立的 Modbus 线上向量 SIL 测试表。
/// @return 全部向量通过时返回 0，否则返回 1。
int main(void)
{
    uint32_t pass = 0U;
    uint32_t fail = 0U;
    const uint32_t total = (uint32_t)(sizeof(tests) / sizeof(tests[0]));

    printf("=== modbus wire-vector SIL Tests ===\n");
    for (uint32_t i = 0U; i < total; i++)
    {
        printf("  [%lu/%lu] %s ... ", (unsigned long)(i + 1U),
               (unsigned long)total, tests[i].name);
        if (tests[i].fn())
        {
            pass++;
        }
        else
        {
            fail++;
        }
    }
    printf("\n=== %lu/%lu passed", (unsigned long)pass,
           (unsigned long)total);
    if (fail > 0U)
    {
        printf(", %lu FAILED", (unsigned long)fail);
    }
    printf(" ===\n");
    return (fail > 0U) ? 1 : 0;
}
