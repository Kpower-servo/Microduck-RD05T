/// @file main.c
/// @brief PB405.01 task-driven BMI088 / DYNAMIXEL application.

#include "bsp.h"
#include "imu.h"
#include "systick.h"
#include "dynamixel_slave.h"


int main(void)
{
    bsp_init();
    imu_init();
    dynamixel_slave_init();

    for (;;) {
        const uint32_t elapsed_us = systick_take_us();
        (void)task_on_step(&g_task_handler, elapsed_us);
    }
}
