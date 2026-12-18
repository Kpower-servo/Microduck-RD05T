/// @file  critical.c
/// @brief 全局临界区实现。

#include "critical.h"

#if defined(__ARM_ARCH_6M__) || defined(__ARM_ARCH_7M__) || defined(__ARM_ARCH_7EM__) || \
    defined(__ARM_ARCH_8M_BASE__) || defined(__ARM_ARCH_8M_MAIN__)
#define CRITICAL_HAS_ARM_PRIMASK 1
#else
#define CRITICAL_HAS_ARM_PRIMASK 0
#endif

#if CRITICAL_HAS_ARM_PRIMASK
#if defined(__has_include)
#if __has_include("cmsis_compiler.h")
#include "cmsis_compiler.h"
#elif __has_include("../../Core/cmsis_compiler.h")
#include "../../Core/cmsis_compiler.h"
#else
#error "CMSIS compiler header not found"
#endif
#else
#include "../../Core/cmsis_compiler.h"
#endif
#endif

uint32_t critical_enter(void)
{
#if CRITICAL_HAS_ARM_PRIMASK
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    return primask;
#else
    return 0U;
#endif
}

void critical_exit(uint32_t primask)
{
#if CRITICAL_HAS_ARM_PRIMASK
    __set_PRIMASK(primask);
#else
    (void)primask;
#endif
}
