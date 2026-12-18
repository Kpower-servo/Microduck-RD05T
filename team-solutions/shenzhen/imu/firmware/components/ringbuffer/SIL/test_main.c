/// @file  test_main.c
/// @brief 环形缓冲区组件 SIL 测试。
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include "compat.h"
#include "ringbuffer.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while(0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

static uint8_t g_buf[256];
static struct ringbuffer g_rb;

/*==========================================================================
 * 初始化
 *==========================================================================*/

/// @brief 验证初始化成功、NULL/零/过小/过大尺寸的拒绝行为，以及最小尺寸。
static bool test_init(void)
{
    ASSERT(ringbuffer_init(&g_rb, g_buf, sizeof(g_buf)) == 0, "init ok");
    ASSERT(ringbuffer_data_len(&g_rb) == 0, "empty after init");

    ASSERT(ringbuffer_init(&g_rb, NULL, 256) == EINVAL, "NULL buf");
    ASSERT(ringbuffer_init(&g_rb, g_buf, 0) == EINVAL, "zero size");
    ASSERT(ringbuffer_init(&g_rb, g_buf, 3) == EINVAL, "size < 4 aligns to 0");
    ASSERT(ringbuffer_init(&g_rb, g_buf, 0x80000004U) == EINVAL,
           "size exceeding packed index capacity rejected");

    ASSERT(ringbuffer_init(&g_rb, g_buf, 4) == 0, "min size 4");
    ASSERT(ringbuffer_data_len(&g_rb) == 0, "empty min size");

    PASS("init");
    return true;
}

/// @brief 验证 C11 原子字段在宿主平台上是无锁的。
/// @note 这在宿主平台上部分覆盖了 RINGBUFFER-UV-001；目标 MCU 构建仍须
///       通过各自的工具链运行确认无锁。
static bool test_init_atomic(void)
{
    struct ringbuffer rb;
    uint8_t buf[8] = {0};

    ASSERT(ringbuffer_init(&rb, buf, sizeof(buf)) == 0, "init for lock-free check");
    ASSERT(atomic_is_lock_free(&rb.read_state),
           "read_state is lock-free on host");
    ASSERT(atomic_is_lock_free(&rb.write_state),
           "write_state is lock-free on host");

    PASS("init_atomic");
    return true;
}

/// @brief 验证动态对象的所有权关系，且不转移后备存储。
static bool test_create_delete(void)
{
    uint8_t storage[8] = {0};
    ringbuffer_t ring = ringbuffer_create(storage, sizeof(storage));

    ASSERT(ring != NULL, "create succeeds");
    ASSERT(ringbuffer_putchar(ring, 0x5AU) == 0,
           "created object is immediately usable");
    ASSERT(ringbuffer_create(NULL, sizeof(storage)) == NULL,
           "initialization failure returns NULL");
    ASSERT(ringbuffer_delete(NULL) == EINVAL, "NULL owner rejected");
    ASSERT(ringbuffer_delete(&ring) == 0, "delete succeeds");
    ASSERT(ring == NULL, "delete clears owned pointer");
    ASSERT(ringbuffer_delete(&ring) == EINVAL, "NULL object rejected");

    storage[0] = 0xA5U;
    ASSERT(storage[0] == 0xA5U, "borrowed backing storage remains caller-owned");

    PASS("create_delete");
    return true;
}

/// @brief 锁定已实现的四字节尺寸归一化行为。
static bool test_init_size_boundary(void)
{
    struct ringbuffer rb;
    uint8_t buffer[8] = {0};
    const uint8_t input[5] = {1U, 2U, 3U, 4U, 5U};

    ASSERT(ringbuffer_init(&rb, buffer, 6U) == 0,
           "six-byte storage is accepted by the implementation");
    ASSERT(rb.buffer_size == 4U,
           "six-byte storage is rounded down to four bytes");
    ASSERT(ringbuffer_put(&rb, input, sizeof(input)) == 4U,
           "normalized capacity limits writes to four bytes");

    PASS("init_size_boundary");
    return true;
}

/// @brief 在测试容量范围内穷举初始化尺寸与批量读写长度。
static bool test_init_matrix(void)
{
    uint8_t storage[256];
    uint8_t input[256];
    uint8_t output[256];

    for (uint32_t i = 0U; i < sizeof(input); i++)
    {
        input[i] = (uint8_t)i;
    }
    for (uint32_t requested_size = 0U;
         requested_size <= sizeof(storage); requested_size++)
    {
        struct ringbuffer rb;
        const uint32_t expected_size = requested_size & ~3UL;
        const error_t expected_result = (expected_size == 0U) ? EINVAL : 0;

        ASSERT(ringbuffer_init(&rb, storage, requested_size) == expected_result,
               "every initialization length follows normalization contract");
        if (expected_result != 0)
        {
            continue;
        }
        ASSERT(rb.buffer_size == expected_size,
               "normalized capacity matches every requested size");
        for (uint32_t length = 0U; length <= expected_size; length++)
        {
            ASSERT(ringbuffer_reset(&rb) == 0, "reset length case");
            ASSERT(ringbuffer_put(&rb, input, length) == length,
                   "write every accepted length");
            ASSERT(ringbuffer_data_len(&rb) == length,
                   "publish every accepted length");
            ASSERT(ringbuffer_get(&rb, output, length) == length,
                   "read every accepted length");
            ASSERT(memcmp(input, output, length) == 0,
                   "preserve every accepted payload length");
        }
        ASSERT(ringbuffer_reset(&rb) == 0, "reset oversized case");
        ASSERT(ringbuffer_put(&rb, input, expected_size + 1U) == expected_size,
               "capacity plus one is truncated safely");
    }

    PASS("init_matrix");
    return true;
}

/// @brief 验证两个调用方持有的环形缓冲区之间不共享状态。
static bool test_isolation(void)
{
    struct ringbuffer first;
    struct ringbuffer second;
    uint8_t first_storage[8] = {0};
    uint8_t second_storage[8] = {0};
    uint8_t value = 0U;

    ASSERT(ringbuffer_init(&first, first_storage, sizeof(first_storage)) == 0,
           "initialize first instance");
    ASSERT(ringbuffer_init(&second, second_storage, sizeof(second_storage)) == 0,
           "initialize second instance");
    ASSERT(ringbuffer_putchar(&first, 0x11U) == 0 &&
           ringbuffer_putchar(&second, 0x22U) == 0,
           "write independent values");
    ASSERT(ringbuffer_getchar(&second, &value) == 0 && value == 0x22U,
           "second instance preserves its value");
    ASSERT(ringbuffer_data_len(&first) == 1U,
           "reading second does not consume first");
    ASSERT(ringbuffer_getchar(&first, &value) == 0 && value == 0x11U,
           "first instance preserves its value");

    PASS("isolation");
    return true;
}

/*==========================================================================
 * 单字节读写
 *==========================================================================*/
/// @brief 验证单字节写入与读取产生的数据正确。
static bool test_putchar_getchar(void)
{
    ringbuffer_init(&g_rb, g_buf, sizeof(g_buf));

    ASSERT(ringbuffer_putchar(&g_rb, 0xAA) == 0, "put ok");
    ASSERT(ringbuffer_data_len(&g_rb) == 1, "len=1");

    uint8_t d;
    ASSERT(ringbuffer_getchar(&g_rb, &d) == 0, "get ok");
    ASSERT(d == 0xAA, "data match");
    ASSERT(ringbuffer_data_len(&g_rb) == 0, "empty after get");

    PASS("putchar_getchar");
    return true;
}

/*==========================================================================
 * 填充与排空
 *==========================================================================*/
/// @brief 验证填满后完全排空，包括溢出与下溢的拒绝行为。
static bool test_fill_boundary(void)
{
    ringbuffer_init(&g_rb, g_buf, sizeof(g_buf));

    for (uint32_t i = 0; i < sizeof(g_buf); i++)
        ASSERT(ringbuffer_putchar(&g_rb, (uint8_t)(i & 0xFF)) == 0, "fill");
    ASSERT(ringbuffer_data_len(&g_rb) == sizeof(g_buf), "full");
    ASSERT(ringbuffer_putchar(&g_rb, 0xFF) != 0, "overflow");

    for (uint32_t i = 0; i < sizeof(g_buf); i++)
    {
        uint8_t d;
        ASSERT(ringbuffer_getchar(&g_rb, &d) == 0, "drain");
        ASSERT(d == (uint8_t)(i & 0xFF), "data match");
    }
    ASSERT(ringbuffer_data_len(&g_rb) == 0, "empty");
    ASSERT(ringbuffer_getchar(&g_rb, &(uint8_t){0}) != 0, "underflow");

    PASS("fill_boundary");
    return true;
}

/*==========================================================================
 * 批量读写
 *==========================================================================*/
/// @brief 验证批量写入 100 字节后读回的数据一致。
static bool test_bulk(void)
{
    ringbuffer_init(&g_rb, g_buf, sizeof(g_buf));

    uint8_t w[100];
    for (uint32_t i = 0; i < 100; i++)
    {
        w[i] = (uint8_t)(i & 0xFF);
    }
    ASSERT(ringbuffer_put(&g_rb, w, 100) == 100, "bulk write");
    ASSERT(ringbuffer_data_len(&g_rb) == 100, "len=100");

    uint8_t r[100];
    ASSERT(ringbuffer_get(&g_rb, r, 100) == 100, "bulk read");
    ASSERT(memcmp(w, r, 100) == 0, "data match");

    PASS("bulk");
    return true;
}

/*==========================================================================
 * 复位
 *==========================================================================*/
/// @brief 验证复位会清除全部数据。
static bool test_reset(void)
{
    ringbuffer_init(&g_rb, g_buf, sizeof(g_buf));
    ringbuffer_putchar(&g_rb, 0xAA);
    ringbuffer_putchar(&g_rb, 0xBB);
    ASSERT(ringbuffer_data_len(&g_rb) == 2, "len=2");

    ASSERT(ringbuffer_reset(&g_rb) == 0, "reset ok");
    ASSERT(ringbuffer_data_len(&g_rb) == 0, "empty after reset");

    PASS("reset");
    return true;
}

/*==========================================================================
 * 边界：最小容量下的回绕
 *==========================================================================*/
/// @brief 验证最小容量下经历 1000 次回绕后数据完整性依然正确。
static bool test_wraparound_boundary(void)
{
    uint8_t buf[8];
    ringbuffer_init(&g_rb, buf, 8);

    for (uint32_t i = 0; i < 1000; i++)
    {
        ASSERT(ringbuffer_putchar(&g_rb, (uint8_t)(i & 0xFF)) == 0, "put");
        uint8_t d;
        ASSERT(ringbuffer_getchar(&g_rb, &d) == 0, "get");
        ASSERT(d == (uint8_t)(i & 0xFF), "match");
    }

    PASS("wraparound_boundary");
    return true;
}

/*==========================================================================
 * 边界：填满后读一个写一个
 *==========================================================================*/
/// @brief 验证 10000 次单字节读写循环保持数据完整性。
static bool test_stress_sequential(void)
{
    uint8_t buf[16];
    ringbuffer_init(&g_rb, buf, 16);

    for (uint32_t i = 0; i < 10000; i++)
    {
        ringbuffer_putchar(&g_rb, (uint8_t)(i & 0xFF));
        uint8_t d;
        ringbuffer_getchar(&g_rb, &d);
        ASSERT(d == (uint8_t)(i & 0xFF), "stress match");
    }

    PASS("stress_sequential");
    return true;
}

/*==========================================================================
 * 边界：部分读取
 *==========================================================================*/
/// @brief 验证部分读取返回所请求的子集，并保留其余数据。
static bool test_read_boundary(void)
{
    ringbuffer_init(&g_rb, g_buf, sizeof(g_buf));

    for (uint32_t i = 0; i < 50; i++)
        ringbuffer_putchar(&g_rb, (uint8_t)i);

    uint8_t r[30];
    uint32_t got = ringbuffer_get(&g_rb, r, 30);
    ASSERT(got == 30, "partial read 30");
    for (uint32_t i = 0; i < 30; i++)
        ASSERT(r[i] == (uint8_t)i, "partial data");

    ASSERT(ringbuffer_data_len(&g_rb) == 20, "remaining 20");

    got = ringbuffer_get(&g_rb, r, 30);
    ASSERT(got == 20, "read remaining");
    for (uint32_t i = 0; i < 20; i++)
        ASSERT(r[i] == (uint8_t)(30 + i), "remaining data");

    PASS("read_boundary");
    return true;
}

/*==========================================================================
 * 边界：填满后的部分写入
 *==========================================================================*/
/// @brief 验证向接近满的缓冲区部分写入时只写入可用空间。
static bool test_write_boundary(void)
{
    uint8_t buf[8];
    ringbuffer_init(&g_rb, buf, 8);

    uint8_t w[4] = {0x01, 0x02, 0x03, 0x04};
    ASSERT(ringbuffer_put(&g_rb, w, 4) == 4, "write 4");

    uint8_t w2[8] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x11, 0x22};
    uint32_t written = ringbuffer_put(&g_rb, w2, 8);
    ASSERT(written == 4, "only 4 written (4 remaining)");

    uint8_t r[8];
    uint32_t got = ringbuffer_get(&g_rb, r, 8);
    ASSERT(got == 8, "read all 8");
    ASSERT(r[0] == 0x01, "first");
    ASSERT(r[4] == 0xAA, "fifth");

    PASS("write_boundary");
    return true;
}

/// @brief 验证 DMA 更新的地址校验、回绕、溢出以及过期采样的拒绝行为。
static bool test_dma_boundary(void)
{
    uint8_t buffer[16] = {0};
    uintptr_t base = (uintptr_t)buffer;

    ASSERT(ringbuffer_init(&g_rb, buffer, sizeof(buffer)) == 0, "init");
    ASSERT(ringbuffer_dma_update(&g_rb, base + 12U, base) == 0, "DMA advance");
    ASSERT(ringbuffer_data_len(&g_rb) == 12U, "DMA produced twelve bytes");
    ASSERT(ringbuffer_dma_update(&g_rb, base, base + 12U) == 0, "DMA wrap");
    ASSERT(ringbuffer_data_len(&g_rb) == 16U, "DMA wrap filled buffer");
    ASSERT(ringbuffer_dma_update(&g_rb, base + 1U, base) == ENOSPC,
           "DMA overrun is reported");
    ASSERT(ringbuffer_data_len(&g_rb) == 16U,
           "DMA overrun does not publish an invalid write position");
    ASSERT(ringbuffer_reset(&g_rb) == 0, "reset after DMA overrun");
    ASSERT(ringbuffer_dma_update(&g_rb, base + 4U, base + 8U) == EINVAL,
           "stale DMA sample is rejected");
    ASSERT(ringbuffer_dma_update(&g_rb, base - 1U, base) == EINVAL, "reject address below buffer");

    PASS("dma_boundary");
    return true;
}

/*==========================================================================
 * 压力测试：一百万次随机操作
 *==========================================================================*/
/// @brief 执行一百万次带固定种子的随机读写操作并验证数据完整性。
static bool test_stress_random(void)
{
    uint8_t buf[64];
    ringbuffer_init(&g_rb, buf, 64);

    const uint32_t seed = 0x52494E47U;
    printf("\n    seed=%u ", seed);
    srand(seed);

    uint8_t expected[64];
    uint32_t head = 0, tail = 0, count = 0;

    for (uint32_t i = 0; i < 1000000U; i++)
    {
        if (rand() % 2 == 0 && count < 64)
        {
            /* 写入 */
            uint32_t len = (uint32_t)(rand() % 8) + 1;
            if (len > 64 - count) len = 64 - count;
            uint8_t w[8];
            for (uint32_t j = 0; j < len; j++)
            {
                w[j] = (uint8_t)(rand() & 0xFF);
                expected[(head + j) % 64] = w[j];
            }
            uint32_t written = ringbuffer_put(&g_rb, w, len);
            ASSERT(written == len, "write ok");
            head = (head + len) % 64;
            count += len;
        }
        else if (count > 0)
        {
            /* 读取 */
            uint32_t len = (uint32_t)(rand() % 8) + 1;
            if (len > count) len = count;
            uint8_t r[8];
            uint32_t got = ringbuffer_get(&g_rb, r, len);
            ASSERT(got == len, "read ok");
            for (uint32_t j = 0; j < len; j++)
            {
                ASSERT(r[j] == expected[(tail + j) % 64], "data match");
            }
            tail = (tail + len) % 64;
            count -= len;
        }
    }

    ASSERT(ringbuffer_data_len(&g_rb) == count, "final count match");
    PASS("stress_random (1M)");
    return true;
}

struct spsc_context
{
    ringbuffer_t ring;
    uint32_t transfer_count;
    _Atomic bool failed;
    _Atomic bool producer_done;
};

/// @brief 由唯一生产者发布一段确定性的字节序列。
static void *_spsc_producer(void *context)
{
    struct spsc_context *test = context;

    for (uint32_t i = 0U; i < test->transfer_count; i++)
    {
        while (ringbuffer_putchar(test->ring, (uint8_t)i) == ENOSPC)
        {
            if (atomic_load_explicit(&test->failed, memory_order_acquire))
            {
                atomic_store_explicit(&test->producer_done, true,
                                      memory_order_release);
                return NULL;
            }
        }
    }
    atomic_store_explicit(&test->producer_done, true, memory_order_release);
    return NULL;
}

/// @brief 消费并校验确定性的 SPSC 字节序列。
static void *_spsc_consumer(void *context)
{
    struct spsc_context *test = context;

    for (uint32_t i = 0U; i < test->transfer_count; i++)
    {
        uint8_t value;
        error_t result;

        for (;;)
        {
            result = ringbuffer_getchar(test->ring, &value);
            if (result == 0)
            {
                break;
            }
            if (result != ENODEV)
            {
                atomic_store_explicit(&test->failed, true,
                                      memory_order_release);
                return NULL;
            }
            if (atomic_load_explicit(&test->failed, memory_order_acquire))
            {
                return NULL;
            }
            if (!atomic_load_explicit(&test->producer_done,
                                      memory_order_acquire))
            {
                continue;
            }
            if (ringbuffer_getchar(test->ring, &value) == 0)
            {
                break;
            }
            atomic_store_explicit(&test->failed, true,
                                  memory_order_release);
            return NULL;
        }
        if (value != (uint8_t)i)
        {
            atomic_store_explicit(&test->failed, true, memory_order_release);
            return NULL;
        }
    }
    return NULL;
}

/// @brief 验证单个生产者与单个消费者在多次回绕切换下的协作。
static bool test_integration_spsc(void)
{
    enum { TRANSFER_COUNT = 200000U };
    uint8_t storage[64] = {0U};
    struct ringbuffer ring;
    struct spsc_context context = {
        .ring = &ring,
        .transfer_count = TRANSFER_COUNT,
        .failed = false,
        .producer_done = false,
    };
    pthread_t producer;
    pthread_t consumer;

    ASSERT(ringbuffer_init(&ring, storage, sizeof(storage)) == 0,
           "initialize concurrent ring");
    ASSERT(pthread_create(&producer, NULL, _spsc_producer, &context) == 0,
           "create SPSC producer");
    ASSERT(pthread_create(&consumer, NULL, _spsc_consumer, &context) == 0,
           "create SPSC consumer");
    ASSERT(pthread_join(producer, NULL) == 0, "join SPSC producer");
    ASSERT(pthread_join(consumer, NULL) == 0, "join SPSC consumer");
    ASSERT(!atomic_load_explicit(&context.failed, memory_order_acquire),
           "SPSC sequence remains ordered");
    ASSERT(ringbuffer_data_len(&ring) == 0U,
           "SPSC ring is empty after all transfers");

    PASS("integration_spsc");
    return true;
}

/*==========================================================================
 * NULL 指针断言
 *==========================================================================*/

/// @brief 验证在 RETURN 断言模式下，每个公开 API 入口都拒绝 NULL 的 self/data。
static bool test_null_error(void)
{
    struct ringbuffer rb;
    uint8_t buf[8] = {0};

    ASSERT(ringbuffer_init(NULL, buf, sizeof(buf)) == EINVAL, "init NULL self");
    ASSERT(ringbuffer_create(NULL, sizeof(buf)) == NULL, "create NULL buffer");
    ASSERT(ringbuffer_delete(NULL) == EINVAL, "delete NULL owner");
    ASSERT(ringbuffer_reset(NULL) == EINVAL, "reset NULL self");
    ASSERT(ringbuffer_data_len(NULL) == 0U, "data_len NULL self");
    ASSERT(ringbuffer_putchar(NULL, 0xAA) == EINVAL, "putchar NULL self");
    ASSERT(ringbuffer_getchar(NULL, &(uint8_t){0}) == EINVAL, "getchar NULL self");

    ringbuffer_init(&rb, buf, sizeof(buf));
    ASSERT(ringbuffer_getchar(&rb, NULL) == EINVAL, "getchar NULL data");

    ASSERT(ringbuffer_put(NULL, &(uint8_t){0xAA}, 1U) == 0U, "put NULL self");
    ASSERT(ringbuffer_put(&rb, NULL, 1U) == 0U, "put NULL data");
    ASSERT(ringbuffer_get(NULL, buf, 1U) == 0U, "get NULL self");
    ASSERT(ringbuffer_get(&rb, NULL, 1U) == 0U, "get NULL buffer");
    ASSERT(ringbuffer_dma_update(NULL, (uintptr_t)buf, (uintptr_t)buf) == EINVAL,
           "dma_update NULL self");

    PASS("null_error");
    return true;
}

/*==========================================================================
 * 零长度边界
 *==========================================================================*/

/// @brief 验证零长度的写入与读取是空操作，且返回零。
static bool test_zero_boundary(void)
{
    ringbuffer_init(&g_rb, g_buf, sizeof(g_buf));

    ASSERT(ringbuffer_put(&g_rb, &(uint8_t){0xAA}, 0U) == 0U, "put zero length");
    ASSERT(ringbuffer_data_len(&g_rb) == 0U, "empty after zero put");
    ASSERT(ringbuffer_get(&g_rb, g_buf, 0U) == 0U, "get zero length");

    ringbuffer_putchar(&g_rb, 0x55);
    ASSERT(ringbuffer_data_len(&g_rb) == 1U, "one byte after zero tests");

    PASS("zero_boundary");
    return true;
}

/*==========================================================================
 * 快速复位与复用（健壮性——状态快速变化）
 *==========================================================================*/

/// @brief 验证 1000 次快速复位循环后对象仍处于可复用的干净状态。
static bool test_reset_boundary(void)
{
    uint8_t buf[8] = {0};

    ringbuffer_init(&g_rb, buf, sizeof(buf));
    for (uint32_t cycle = 0U; cycle < 1000U; cycle++)
    {
        ASSERT(ringbuffer_putchar(&g_rb, 0x01) == 0, "rapid put 1");
        ASSERT(ringbuffer_putchar(&g_rb, 0x02) == 0, "rapid put 2");
        ASSERT(ringbuffer_putchar(&g_rb, 0x03) == 0, "rapid put 3");
        ASSERT(ringbuffer_data_len(&g_rb) == 3U, "rapid len=3");
        ASSERT(ringbuffer_reset(&g_rb) == 0, "rapid reset");
        ASSERT(ringbuffer_data_len(&g_rb) == 0U, "rapid empty");
        ASSERT(ringbuffer_putchar(&g_rb, 0xAA) == 0, "rapid reuse");
        uint8_t d;
        ASSERT(ringbuffer_getchar(&g_rb, &d) == 0, "rapid read");
        ASSERT(d == 0xAA, "rapid match");
    }

    PASS("reset_boundary");
    return true;
}

/*==========================================================================
 * DMA 恢复（健壮性——溢出后走正常路径）
 *==========================================================================*/

/// @brief 验证 DMA 溢出并复位后，普通的读写路径能够恢复正常。
static bool test_dma_error(void)
{
    uint8_t buf[16] = {0};

    ringbuffer_init(&g_rb, buf, sizeof(buf));

    /* 分两步 DMA 填充缓冲区：8 + 8 = 16 字节。 */
    ASSERT(ringbuffer_dma_update(&g_rb, (uintptr_t)(buf + 8U),
                                 (uintptr_t)buf) == 0, "DMA step1");
    ASSERT(ringbuffer_data_len(&g_rb) == 8U, "DMA len=8");
    ASSERT(ringbuffer_dma_update(&g_rb, (uintptr_t)(buf + sizeof(buf)),
                                 (uintptr_t)(buf + 8U)) == 0, "DMA step2 wrap");
    ASSERT(ringbuffer_data_len(&g_rb) == 16U, "DMA full");

    /* 溢出：空间已耗尽。 */
    ASSERT(ringbuffer_dma_update(&g_rb, (uintptr_t)(buf + 4U),
                                 (uintptr_t)buf) == ENOSPC, "DMA overrun");
    ASSERT(ringbuffer_reset(&g_rb) == 0, "recovery reset");
    ASSERT(ringbuffer_data_len(&g_rb) == 0U, "recovery empty");
    ASSERT(ringbuffer_putchar(&g_rb, 0x42) == 0, "recovery put");
    ASSERT(ringbuffer_data_len(&g_rb) == 1U, "recovery has data");

    uint8_t d;
    ASSERT(ringbuffer_getchar(&g_rb, &d) == 0, "recovery get");
    ASSERT(d == 0x42, "recovery data match");

    PASS("dma_error");
    return true;
}

/*==========================================================================
 * 测试注册
 *==========================================================================*/
static const test_t tests[] = {
    {"init",           test_init},
    {"init_atomic", test_init_atomic},
    {"create_delete", test_create_delete},
    {"init_size_boundary", test_init_size_boundary},
    {"init_matrix", test_init_matrix},
    {"isolation", test_isolation},
    {"putchar_getchar", test_putchar_getchar},
    {"fill_boundary",     test_fill_boundary},
    {"bulk",           test_bulk},
    {"reset",          test_reset},
    {"wraparound_boundary",     test_wraparound_boundary},
    {"stress_sequential", test_stress_sequential},
    {"read_boundary",   test_read_boundary},
    {"write_boundary",  test_write_boundary},
    {"dma_boundary", test_dma_boundary},
    {"stress_random",  test_stress_random},
    {"integration_spsc", test_integration_spsc},
    {"null_error", test_null_error},
    {"zero_boundary",    test_zero_boundary},
    {"reset_boundary", test_reset_boundary},
    {"dma_error",   test_dma_error},
};

int main(void)
{
    uint32_t pass = 0, fail = 0, total = sizeof(tests) / sizeof(tests[0]);
    printf("=== ringbuffer SIL Tests ===\n");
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
