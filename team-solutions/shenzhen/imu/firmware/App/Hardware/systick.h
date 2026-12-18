/// @file systick.h
/// @brief Polled microsecond time base and independent blocking delays.

#ifndef SYSTICK_H
#define SYSTICK_H

#include <stdint.h>

/// @brief Start the 24-bit SysTick downcounter at AHB/8 without its interrupt.
/// @details Call after setting a whole-MHz clock; leave it unchanged until
///          reinitialization. At 180 MHz the hardware runs at
///          22.5 MHz; software converts elapsed ticks to whole microseconds and
///          carries the fractional remainder across calls.
void systick_init(void);

/// @brief Take elapsed microseconds since the previous call, or initialization.
/// @details Use from one foreground context only. Call at intervals below one
///          hardware wrap: less than 745 ms at 180 MHz. Multiple wraps cannot
///          be recovered without an interrupt. Blocking delays do not consume
///          this function's reference, and their duration counts in its result.
/// @return Whole elapsed microseconds; sub-microsecond fractions are retained.
uint32_t systick_take_us(void);

/// @brief Block for at least the requested milliseconds after initialization.
/// @param ms [in] Delay duration in milliseconds; zero returns immediately.
void systick_delay_ms(uint32_t ms);

#endif
