/// @file systick.c
/// @brief Polled Cortex-M SysTick microsecond time base without interrupts.

#include "systick.h"

#include "at32m412_416.h"

static uint32_t _systick_last_count;
static uint32_t _systick_fraction;
static uint32_t _systick_tick_divisor;

/// @brief Sample elapsed microseconds using an independent counter reference.
/// @param last_count [in,out] Previous 24-bit downcounter sample.
/// @param fraction [in,out] Fractional microsecond numerator carried between samples.
/// @return Whole elapsed microseconds after initialization.
static uint32_t _systick_elapsed_us(uint32_t *last_count, uint32_t *fraction)
{
    uint32_t now;
    uint32_t ticks;
    uint32_t elapsed_us;

    now = SysTick->VAL;
    ticks = (*last_count - now) & SysTick_LOAD_RELOAD_Msk;
    *last_count = now;
    /* Convert AHB/8 ticks to core cycles; the 24-bit delta fits in 32 bits. */
    ticks = ticks * 8U + *fraction;
    elapsed_us = ticks / _systick_tick_divisor;
    *fraction = ticks % _systick_tick_divisor;
    return elapsed_us;
}

/// @brief Wait using a private counter reference that leaves task timing intact.
/// @param remaining_us [in] Minimum delay in microseconds; zero returns immediately.
static void _systick_delay(uint32_t remaining_us)
{
    uint32_t last_count;
    uint32_t fraction = 0U;

    last_count = SysTick->VAL;
    while (remaining_us != 0U) {
        uint32_t elapsed_us = _systick_elapsed_us(&last_count, &fraction);

        if (elapsed_us >= remaining_us) {
            return;
        }
        remaining_us -= elapsed_us;
    }
}

void systick_init(void)
{
    SysTick->CTRL = 0U;
    SysTick->LOAD = SysTick_LOAD_RELOAD_Msk;
    SysTick->VAL = 0U;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
    _systick_fraction = 0U;
    _systick_last_count = 0U;
    /* The board clock is 180 MHz, or 180 core cycles per microsecond. */
    _systick_tick_divisor = system_core_clock / 1000000U;

    /* CLKSOURCE=0 selects AHB/8; TICKINT remains clear. */
    SysTick->CTRL = SysTick_CTRL_ENABLE_Msk;
    do {
        /* VAL=0 is reloaded on the first clock, not by the register write. */
        _systick_last_count = SysTick->VAL;
    } while (_systick_last_count == 0U);
}

uint32_t systick_take_us(void)
{
    return _systick_elapsed_us(&_systick_last_count, &_systick_fraction);
}

void systick_delay_ms(uint32_t ms)
{
    while (ms-- != 0U) {
        _systick_delay(1000U);
    }
}
