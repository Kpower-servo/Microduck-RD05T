#ifndef _TASK_COMPAT_H_
#define _TASK_COMPAT_H_
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#if TASK_SIL_ALLOC_HOOK
void *task_test_malloc(size_t size);
#endif
#endif
