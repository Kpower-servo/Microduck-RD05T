/// @file uart1.h
/// @brief USART1 driver for the PB405.01 switched RX/TX line.

#ifndef UART1_H
#define UART1_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// @brief Configure PA11 direction, PA9 RX / PA10 TX with pin swap and DMA.
/// @details Call after clock setup, before task stepping; starts in receive mode.
/// @param baudrate Serial bit rate in bits per second.
void uart1_init(uint32_t baudrate);

/// @brief Change the baud rate after transmission has completed.
void uart1_set_baudrate(uint32_t baudrate);

/// @brief Report whether transmission still awaits completion in uart1_read().
bool uart1_tx_busy(void);

/// @brief Copy len bytes and start DMA transmission without waiting.
/// @details Calls while transmitting are ignored. Poll uart1_read() to finish
///          transmission and return the line to receive mode.
/// @param data Valid buffer containing at least len bytes.
/// @param len Number of bytes to send, from 1 to 1024.
void uart1_write(const void *data, uint32_t len);

/// @brief Copy up to max received bytes into the caller buffer.
/// @details Returns 0 without touching data or IO while TX is in progress.
///          After DMA and USART TDC complete, switches to RX and resumes reads.
///          Single foreground consumer; drain within 10.24 ms at 1 Mbps.
/// @param data Writable buffer with capacity of at least max bytes.
/// @param max Maximum number of bytes to copy.
/// @return Number of bytes copied.
uint32_t uart1_read(uint8_t *data, uint32_t max);

#endif
