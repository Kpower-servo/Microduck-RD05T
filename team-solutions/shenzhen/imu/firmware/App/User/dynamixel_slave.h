/// @file dynamixel_slave.h
/// @brief BMI088 DYNAMIXEL Protocol 2.0 device with writable communication settings.

#ifndef DYNAMIXEL_SLAVE_H
#define DYNAMIXEL_SLAVE_H

#include <stdint.h>

/// @brief Initialize the DYNAMIXEL device and its control table.
void dynamixel_slave_init(void);

/// @brief Poll UART and advance DYNAMIXEL protocol timing.
/// @details Call on every foreground loop before lower-priority application
///          tasks so packet handling is not delayed by task dispatch.
/// @param elapsed_us Microseconds since the previous foreground loop.
void dynamixel_slave_step(uint32_t elapsed_us);

#endif
