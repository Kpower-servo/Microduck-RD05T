/// @file  critical.h
/// @brief 全局临界区接口。

#ifndef _CRITICAL_H_
#define _CRITICAL_H_

#include "critical_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 进入全局临界区，并捕获进入前的 PRIMASK 状态。
/// @return 中断被禁用之前捕获的 PRIMASK 值。
uint32_t critical_enter(void);

/// @brief 离开全局临界区，并恢复已保存的 PRIMASK 状态。
/// @param primask [in] critical_enter() 返回的 PRIMASK 值。
void critical_exit(uint32_t primask);

#ifdef __cplusplus
}
#endif

#endif /* _CRITICAL_H_ */
