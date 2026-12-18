/// @file  test_main.c
/// @brief task 组件 SIL 测试。
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "compat.h"
#include "task.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while(0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

static struct task g_t;
static bool g_fail_allocation;

/** @brief 为 task_create 提供确定性的分配失败注入。 */
void *task_test_malloc(size_t size)
{
    if (g_fail_allocation)
    {
        return NULL;
    }
    return calloc(1U, size);
}

#if CYCLE_TASK_MAX_NUM > 0
static uint32_t g_cycle_count;
static uint32_t g_cycle_elapsed;

static void _cycle_hook(uint32_t elapsed_us)
{
    g_cycle_count++;
    g_cycle_elapsed = elapsed_us;
}
#endif

static uint32_t g_max_count;
static void _max_hook(uint32_t elapsed_us) { (void)elapsed_us; g_max_count++; }

#if CYCLE_TASK_MAX_NUM > 0
static uint32_t g_delay_count;
static error_t g_delay_result;
static uint32_t g_first_instance_count;
static uint32_t g_second_instance_count;
static uint32_t g_stress_count;
static uint32_t g_stress_elapsed;

static void _first_instance_hook(uint32_t elapsed_us) { (void)elapsed_us; g_first_instance_count++; }
static void _second_instance_hook(uint32_t elapsed_us) { (void)elapsed_us; g_second_instance_count++; }
static void _stress_hook(uint32_t elapsed_us) { g_stress_count++; g_stress_elapsed += elapsed_us; }

static void _delay_hook(uint32_t elapsed_us)
{
    (void)elapsed_us;
    g_delay_count++;
    g_delay_result = task_delay(&g_t, 20U);
}
#endif

#if ONCE_TASK_MAX_NUM > 0
static uint32_t g_once_count;
static uint32_t g_once_elapsed;
static void _once_hook(uint32_t elapsed_us) { g_once_count++; g_once_elapsed = elapsed_us; }

struct once_producer
{
    task_t scheduler;
    uint32_t iterations;
    uint32_t once_index;
};

/** @brief 在一个宿主线程上触发一次性任务。 */
static void *_once_producer_run(void *context)
{
    const struct once_producer *producer = context;

    for (uint32_t i = 0U; i < producer->iterations; i++)
    {
        (void)task_once_trigger(producer->scheduler, producer->once_index);
    }
    return NULL;
}
#endif

static bool test_init(void)
{
    memset(&g_t, 0xA5, sizeof(g_t));
    ASSERT(task_init(&g_t) == 0, "initialize arbitrary object bytes");
    ASSERT(task_on_step(&g_t, 123U) == 0, "mutate initialized scheduler");
#if ONCE_TASK_MAX_NUM > 0
    ASSERT(task_once_register(&g_t, _once_hook, NULL) == 0,
           "register once task before reinitialization");
#endif
#if CYCLE_TASK_MAX_NUM > 0
    ASSERT(task_cycle_register(&g_t, _cycle_hook, 10U) == 0,
           "register cycle task before reinitialization");
#endif
    ASSERT(task_init(&g_t) == 0, "reinitialize quiescent scheduler");
    ASSERT(g_t.total_us == 0U && g_t.index == 0U && !g_t.in_callback,
           "reinitialization clears scheduler runtime state");
#if ONCE_TASK_MAX_NUM > 0
    for (uint32_t i = 0U; i < ONCE_TASK_MAX_NUM; i++)
    {
        ASSERT(!atomic_load_explicit(&g_t.once[i].registered,
                                     memory_order_acquire) &&
                   !atomic_load_explicit(&g_t.once[i].pending,
                                         memory_order_acquire) &&
                   g_t.once[i].hook == NULL && g_t.once[i].last_us == 0U,
               "reinitialization clears every once slot");
    }
#endif
#if CYCLE_TASK_MAX_NUM > 0
    for (uint32_t i = 0U; i < CYCLE_TASK_MAX_NUM; i++)
    {
        ASSERT(g_t.cycle[i].hook == NULL && g_t.cycle[i].cycle == 0U &&
                   g_t.cycle[i].count == 0U,
               "reinitialization clears every cycle slot");
    }
#endif
    PASS("init");
    return true;
}

/** @brief 验证动态调度器的分配与指针所有权。 */
static bool test_dynamic_lifecycle(void)
{
    task_t scheduler;

    g_fail_allocation = true;
    ASSERT(task_create() == NULL, "allocation failure returns NULL");
    g_fail_allocation = false;

    scheduler = task_create();
    ASSERT(scheduler != NULL, "create succeeds");
    ASSERT(task_on_step(scheduler, 1U) == 0,
           "created scheduler is immediately usable");
    ASSERT(task_delete(NULL) == EINVAL, "NULL owner rejected");
    ASSERT(task_delete(&scheduler) == 0, "delete succeeds");
    ASSERT(scheduler == NULL, "delete clears owned pointer");
    ASSERT(task_delete(&scheduler) == EINVAL, "NULL object rejected");

    PASS("dynamic_lifecycle");
    return true;
}

#if CYCLE_TASK_MAX_NUM > 0
static bool test_cycle(void)
{
    task_init(&g_t);
    g_cycle_count = 0;
    g_cycle_elapsed = 0;
    ASSERT(task_cycle_register(&g_t, _cycle_hook, 10) == 0, "register");
    task_on_step(&g_t, 1);
    ASSERT(g_cycle_count == 1 && g_cycle_elapsed == 1U,
           "initial invocation reports elapsed since registration");
    task_on_step(&g_t, 10);
    ASSERT(g_cycle_count == 2 && g_cycle_elapsed == 10U,
           "second invocation reports one full period");
    PASS("cycle");
    return true;
}

static bool test_cycle_periodic(void)
{
    task_init(&g_t);
    g_cycle_count = 0;
    task_cycle_register(&g_t, _cycle_hook, 10);

    /** count 从零开始，因此第一个 step 就立即触发。 */
    task_on_step(&g_t, 1);
    ASSERT(g_cycle_count == 1, "first trigger");
    ASSERT(g_t.cycle[0].count == 10U,
           "initial callback starts a complete period");

    /** 在下一个完整周期的前一个微秒不触发。 */
    task_on_step(&g_t, 9);
    ASSERT(g_cycle_count == 1 && g_t.cycle[0].count == 1U,
           "nine of ten us do not trigger");

    /** 在初始回调之后的第 10 个微秒处精确触发。 */
    task_on_step(&g_t, 1);
    ASSERT(g_cycle_count == 2, "second trigger");

    PASS("cycle_periodic");
    return true;
}

static bool test_cycle_every_step(void)
{
    task_init(&g_t);
    g_cycle_count = 0;
    ASSERT(task_cycle_register(&g_t, _cycle_hook, 0U) == 0,
           "register every-step task");
    task_on_step(&g_t, 0U);
    ASSERT(g_cycle_count == 1, "every-step task fires with zero elapsed");
    task_on_step(&g_t, 5U);
    ASSERT(g_cycle_count == 2, "every-step task fires again");
    task_on_step(&g_t, 7U);
    ASSERT(g_cycle_count == 3, "every-step task fires on every step");
    PASS("cycle_every_step");
    return true;
}

static bool test_multiple_cycles(void)
{
    task_init(&g_t);
    g_cycle_count = 0;
    task_cycle_register(&g_t, _cycle_hook, 5);
    task_cycle_register(&g_t, _cycle_hook, 10);
    task_on_step(&g_t, 10);
    ASSERT(g_cycle_count >= 2, "both cycle tasks triggered at least once");
    PASS("multiple_cycles");
    return true;
}
#endif

static bool test_max_cycles(void)
{
    struct task t;
    task_init(&t);
    g_max_count = 0;
#if CYCLE_TASK_MAX_NUM > 0
    for (uint32_t i = 0U; i < CYCLE_TASK_MAX_NUM; i++)
    {
        ASSERT(task_cycle_register(&t, _max_hook, i + 1U) == 0,
               "register every configured cycle slot");
    }
    ASSERT(task_cycle_register(&t, _max_hook, 1U) == ENOSPC,
           "cycle capacity plus one rejected");
#else
    ASSERT(task_cycle_register(&t, _max_hook, 1U) == ENOTSUP,
           "disabled cycle mode rejected");
#endif
    PASS("max_cycles");
    return true;
}

static bool test_null(void)
{
    ASSERT(task_init(NULL) == EINVAL, "null init");
    ASSERT(task_on_step(NULL, 1) == EINVAL, "null step");
    ASSERT(task_delay(NULL, 1) == EINVAL, "null delay");
    ASSERT(task_cycle_register(NULL, NULL, 1) == EINVAL, "null register");
    PASS("null");
    return true;
}

#if CYCLE_TASK_MAX_NUM > 0
static bool test_cycle_residual(void)
{
    task_init(&g_t);
    g_cycle_count = 0U;
    g_cycle_elapsed = 0U;
    ASSERT(task_cycle_register(&g_t, _cycle_hook, 10U) == 0, "register");

    ASSERT(task_on_step(&g_t, 1U) == 0, "initial step");
    ASSERT(g_cycle_count == 1U && g_cycle_elapsed == 1U,
           "initial immediate invocation");
    ASSERT(g_t.cycle[0].count == 10U,
           "initial invocation arms one full cycle");
    ASSERT(task_on_step(&g_t, 25U) == 0, "oversized step");
    ASSERT(g_cycle_count == 2U, "missed periods coalesced once");
    ASSERT(g_cycle_elapsed == 25U, "coalesced callback reports actual elapsed");
    ASSERT(g_t.cycle[0].count == 10U, "countdown rearmed for a full cycle");
    ASSERT(task_on_step(&g_t, 4U) == 0, "before boundary");
    ASSERT(g_cycle_count == 2U, "not early");
    ASSERT(g_t.cycle[0].count == 6U, "countdown tracks the remaining time");
    ASSERT(task_on_step(&g_t, 1U) == 0, "still before boundary");
    ASSERT(g_cycle_count == 2U, "not early");
    ASSERT(g_t.cycle[0].count == 5U, "countdown tracks the remaining time");
    ASSERT(task_on_step(&g_t, 5U) == 0, "exact boundary");
    ASSERT(g_cycle_count == 3U, "exact boundary fires");
    ASSERT(g_cycle_elapsed == 10U,
           "interval reports the time between the two invocations");

    PASS("cycle_residual");
    return true;
}

/** @brief 验证 total_us 回绕后每次回调的经过时长上报依然正确。 */
static bool test_cycle_wrap(void)
{
    task_init(&g_t);
    g_cycle_count = 0U;
    g_cycle_elapsed = 0U;
    ASSERT(task_cycle_register(&g_t, _cycle_hook, 5U) == 0, "wrap register");
    ASSERT(task_on_step(&g_t, UINT32_MAX - 2U) == 0, "large total");
    ASSERT(g_cycle_count == 1U, "initial fire on large elapsed");
    ASSERT(task_on_step(&g_t, 10U) == 0, "counter wraps");
    ASSERT(g_cycle_count == 2U, "wrapped total preserves next delta");
    ASSERT(g_cycle_elapsed == 10U, "wrapped delta reported correctly");

    PASS("cycle_wrap");
    return true;
}

/** @brief 验证回调自行设置延期的行为，并拒绝周期回调之外的调用。 */
static bool test_delay_context_and_timing(void)
{
    error_t before_callback;
    error_t after_callback;

    task_init(&g_t);
    g_delay_count = 0U;
    g_delay_result = ENODEV;
    before_callback = task_delay(&g_t, 5U);
    ASSERT(task_cycle_register(&g_t, _delay_hook, 5U) == 0,
           "delay task register");

    ASSERT(task_on_step(&g_t, 1U) == 0, "initial delay step");
    ASSERT(g_delay_count == 1U && g_delay_result == 0,
           "callback may set its own delay");

    ASSERT(task_on_step(&g_t, 19U) == 0, "before delayed boundary");
    ASSERT(g_delay_count == 1U, "delay suppresses early invocation");
    ASSERT(task_on_step(&g_t, 1U) == 0, "exact delayed boundary");
    ASSERT(g_delay_count == 2U, "delay expires exactly once");

    after_callback = task_delay(&g_t, 5U);
    ASSERT(before_callback == EINVAL && after_callback == EINVAL,
           "task_delay outside cycle callback must return EINVAL");
    ASSERT(task_delay(NULL, 1U) == EINVAL, "NULL delay rejected");

    PASS("delay_context_and_timing");
    return true;
}
#endif

/** @brief 跨回绕累计十亿次确定性的 step 更新。 */
static bool test_stress_on_step(void)
{
    struct task scheduler;
    uint32_t state = 0x7A5C1234UL;
    uint32_t expected = 0U;

    ASSERT(task_init(&scheduler) == 0, "init stress scheduler");
#if CYCLE_TASK_MAX_NUM > 0
    g_stress_count = 0U;
    g_stress_elapsed = 0U;
    ASSERT(task_cycle_register(&scheduler, _stress_hook, 1000U) == 0,
           "register stress cycle");
#endif
    printf("\n    seed=%lu ", (unsigned long)state);
    for (uint32_t i = 0U; i < 1000000000U; i++)
    {
        state = (state * 1664525UL) + 1013904223UL;
        expected += state;
        (void)task_on_step(&scheduler, state);
    }
    ASSERT(scheduler.total_us == expected,
           "total_us follows modulo-2^32 model");
#if CYCLE_TASK_MAX_NUM > 0
    ASSERT(g_stress_count > 0U, "cycle task exercised during stress");
    ASSERT(scheduler.cycle[0].count > 0U && scheduler.cycle[0].count <= 1000U,
           "cycle countdown stays in valid range after stress");
    ASSERT(g_stress_elapsed <= expected,
           "reported intervals never exceed the elapsed time observed");
#endif
    ASSERT(task_on_step(&scheduler, 1U) == 0,
           "scheduler remains operational after stress");

    PASS("stress_on_step");
    return true;
}

/** @brief 验证计时累计值与回调槽位在各调度器实例之间互相隔离。 */
#if CYCLE_TASK_MAX_NUM > 0
static bool test_multiple_instances(void)
{
    struct task first;
    struct task second;

    g_first_instance_count = 0U;
    g_second_instance_count = 0U;
    ASSERT(task_init(&first) == 0 && task_init(&second) == 0,
           "initialize two schedulers");
    ASSERT(task_cycle_register(&first, _first_instance_hook, 10U) == 0 &&
           task_cycle_register(&second, _second_instance_hook, 10U) == 0,
           "register independent hooks");
    ASSERT(task_on_step(&first, 1U) == 0, "advance first scheduler");
    ASSERT(g_first_instance_count == 1U && g_second_instance_count == 0U,
           "first scheduler does not execute second hook");
    ASSERT(task_on_step(&second, 1U) == 0, "advance second scheduler");
    ASSERT(g_first_instance_count == 1U && g_second_instance_count == 1U,
           "second scheduler does not execute first hook");

    PASS("multiple_instances");
    return true;
}
#endif

/** @brief 验证并发的多个一次性任务生产者会合并为一次回调。 */
#if ONCE_TASK_MAX_NUM > 0
static bool test_once_concurrent(void)
{
    enum { PRODUCER_COUNT = 4, ITERATIONS_PER_PRODUCER = 50000 };
    struct task scheduler;
    pthread_t threads[PRODUCER_COUNT];
    struct once_producer producers[PRODUCER_COUNT];
    uint32_t once_index = UINT32_MAX;

    ASSERT(task_init(&scheduler) == 0, "initialize concurrent scheduler");
    ASSERT(task_once_register(&scheduler, _once_hook, &once_index) == 0,
           "register concurrent once task");
    g_once_count = 0U;
    ASSERT(task_on_step(&scheduler, 0U) == 0,
           "consume registration callback before producers");
    g_once_count = 0U;

    for (uint32_t i = 0U; i < PRODUCER_COUNT; i++)
    {
        producers[i] = (struct once_producer){
            .scheduler = &scheduler,
            .iterations = ITERATIONS_PER_PRODUCER,
            .once_index = once_index,
        };
        ASSERT(pthread_create(&threads[i], NULL, _once_producer_run,
                              &producers[i]) == 0,
               "create once producer");
    }
    for (uint32_t i = 0U; i < PRODUCER_COUNT; i++)
    {
        ASSERT(pthread_join(threads[i], NULL) == 0, "join once producer");
    }
    ASSERT(atomic_load_explicit(&scheduler.once[once_index].pending,
                                memory_order_acquire),
           "concurrent producers leave one pending callback");
    ASSERT(task_on_step(&scheduler, 0U) == 0 && g_once_count == 1U,
           "concurrent triggers coalesce into one callback");
    ASSERT(task_on_step(&scheduler, 0U) == 0 && g_once_count == 1U,
           "coalesced callback executes exactly once");

    PASS("once_concurrent");
    return true;
}

/** @brief 注册全部已配置的一次性槽位，并拒绝超出容量的一次注册。 */
static bool test_max_once_slots(void)
{
    struct task scheduler;

    ASSERT(task_init(&scheduler) == 0, "initialize once-slot capacity test");
    for (uint32_t i = 0U; i < ONCE_TASK_MAX_NUM; i++)
    {
        uint32_t index = UINT32_MAX;

        ASSERT(task_once_register(&scheduler, _once_hook, &index) == 0,
               "register every configured once slot");
        ASSERT(index == i, "once slots are allocated in index order");
    }
    ASSERT(task_once_register(&scheduler, _once_hook, NULL) == ENOSPC,
           "once capacity plus one rejected");

    PASS("max_once_slots");
    return true;
}

static bool test_once_mode(void)
{
    uint32_t index = UINT32_MAX;

    task_init(&g_t);
    g_once_count = 0U;
    g_once_elapsed = 0U;
    ASSERT(task_once_trigger(&g_t, 0U) == EINVAL,
           "unregistered once slot rejected");
    ASSERT(task_once_register(&g_t, _once_hook, &index) == 0, "once register");
    ASSERT(index < ONCE_TASK_MAX_NUM, "valid once index");
    ASSERT(task_on_step(&g_t, 0U) == 0, "registration trigger");
    ASSERT(g_once_count == 1U && g_once_elapsed == 0U,
           "registration invokes once with zero elapsed");
    ASSERT(task_on_step(&g_t, 0U) == 0, "idle step");
    ASSERT(g_once_count == 1U, "not repeated");
    ASSERT(task_once_trigger(&g_t, index) == 0, "explicit trigger");
    ASSERT(task_once_trigger(&g_t, index) == 0,
           "repeated trigger remains pending");
    ASSERT(task_on_step(&g_t, 5U) == 0, "trigger step");
    ASSERT(g_once_count == 2U && g_once_elapsed == 5U,
           "explicit trigger reports five us since last");
    atomic_store_explicit(&g_t.once[index].pending, true,
                          memory_order_release);
    ASSERT(task_once_trigger(&g_t, index) == 0,
           "trigger accepts already-pending state");
    ASSERT(task_on_step(&g_t, 0U) == 0 && g_once_count == 3U,
           "true pending state executes exactly once");
    ASSERT(task_once_trigger(&g_t, ONCE_TASK_MAX_NUM) == EINVAL,
           "bad index rejected");

    PASS("once_mode");
    return true;
}
#endif

static const test_t tests[] = {
    {"init",            test_init},
    {"dynamic_lifecycle", test_dynamic_lifecycle},
#if CYCLE_TASK_MAX_NUM > 0
    {"cycle",           test_cycle},
    {"cycle_periodic",  test_cycle_periodic},
    {"cycle_every_step", test_cycle_every_step},
    {"multiple_cycles", test_multiple_cycles},
#endif
    {"max_cycles",      test_max_cycles},
    {"null",            test_null},
#if CYCLE_TASK_MAX_NUM > 0
    {"cycle_residual",  test_cycle_residual},
    {"cycle_wrap",      test_cycle_wrap},
    {"delay_context_and_timing", test_delay_context_and_timing},
#endif
    {"stress_on_step",  test_stress_on_step},
#if CYCLE_TASK_MAX_NUM > 0
    {"multiple_instances", test_multiple_instances},
#endif
#if ONCE_TASK_MAX_NUM > 0
    {"once_concurrent", test_once_concurrent},
    {"max_once_slots",  test_max_once_slots},
    {"once_mode",       test_once_mode},
#endif
};

int main(void)
{
    uint32_t pass = 0, fail = 0, total = sizeof(tests) / sizeof(tests[0]);
    printf("=== task SIL Tests ===\n");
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
