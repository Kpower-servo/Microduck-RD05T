/// @file bsp.h
/// @brief PB405.01 board support package.

#ifndef BSP_H
#define BSP_H

#include <stddef.h>
#include <stdint.h>
#include "task.h"
#include "dynamixel.h"
#define BSP_DEFAULT_ID 1U
#define BSP_DEFAULT_BAUD DYNAMIXEL_BAUD_57600
#define BSP_DEFAULT_RETURN_DELAY_US 500U

/// Parameters persisted together in the two Flash banks.
/// @details The layout is fixed at 12 bytes and is part of the stored format;
///          every field keeps its original offset. `baud` holds the baud
///          selection encoding, which is the same value the control table
///          exposes at address 8; the three bytes above it stay zero so the
///          stored image matches a 32-bit encoding byte for byte.
#pragma pack(push, 1)

struct save
{
    uint8_t id;
    dynamixel_baud_t baud;
    uint32_t return_delay_us;
};
#pragma pack(pop)

/// @brief Byte-for-byte control-table view on the little-endian AT32M412.
/// @details Field offsets match the DYNAMIXEL control table addresses.
#pragma pack(push, 1)
struct dynamixel_table
{
    uint16_t model_number;   /* 0 */
    uint8_t reserved2[4];    /* 2 */
    uint8_t firmware;        /* 6 */
    uint8_t id;              /* 7 */
    uint8_t baud;            /* 8 */
    uint8_t return_delay;    /* 9 */
    uint8_t reserved10[3];   /* 10 */
    uint8_t protocol;        /* 13 */
    uint8_t reserved14[51];  /* 14 */
    uint8_t led;             /* 65 */
    uint8_t reserved66[4];   /* 66 */
    uint8_t hardware_error;  /* 70 */
    uint8_t reserved71[49];  /* 71 */
    uint16_t tick;           /* 120 */
    uint8_t reserved122[2];  /* 122 */
    int16_t gyroX;           /* 124 */
    int16_t gyroY;           /* 126 */
    int16_t gyroZ;           /* 128 */
    uint16_t quaternionX;    /* 130 */
    uint16_t quaternionY;    /* 132 */
    uint16_t quaternionZ;    /* 134 */
    uint8_t reserved136[10]; /* 136 */
    uint8_t temperature;     /* 146 */
    uint8_t reserved147[84]; /* 147 */
};
#pragma pack(pop)

extern struct save g_save;
extern struct dynamixel_table g_table;
extern struct task g_task_handler;

/// @brief Load the newest valid bank, or defaults if neither bank is valid.
void bsp_load(void);

/// @brief Save g_save to an invalid bank first, otherwise the older bank.
/// @return 0 on success, nonzero on Flash erase/write/verification failure.
int32_t bsp_save(void);

/// @brief Configure clock, time base, switch IO, SPI, USART and task manager.
void bsp_init(void);

#endif
