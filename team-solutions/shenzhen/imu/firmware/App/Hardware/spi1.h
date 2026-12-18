/// @file spi1.h
/// @brief Polling SPI1 master for the board BMI088.

#ifndef SPI1_H
#define SPI1_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SPI1_DEVICE_ACCEL = 0,
    SPI1_DEVICE_GYRO = 1
} spi1_device_t;

/// @brief Configure PB3/PB4/PB5 and SPI1 in mode 0 at 5.625 MHz.
void spi1_init(void);

/// @brief Assert one BMI088 chip-select while keeping the other inactive.
/// @param device BMI088 internal device to select.
void spi1_select(spi1_device_t device);

/// @brief Deassert both BMI088 chip-select signals.
void spi1_deselect(void);

/// @brief Exchange bytes over SPI1 using polling and finite timeouts.
/// @param tx Optional transmit buffer; NULL transmits 0xFF.
/// @param rx Optional receive buffer; NULL discards received bytes.
/// @param len Number of bytes to exchange.
/// @return true when all bytes completed, false on a peripheral timeout.
bool spi1_transfer(const uint8_t *tx, uint8_t *rx, size_t len);

#endif
