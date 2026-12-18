/// @file bsp.c
/// @brief PB405.01 board bring-up.

#include "bsp.h"

#include "clock.h"
#include "dynamixel.h"
#include "flash.h"
#include "nvstore.h"
#include "spi1.h"
#include "systick.h"
#include "uart1.h"


struct save g_save;
struct dynamixel_table g_table;
struct task g_task_handler;
static struct nvstore g_nvstore;

void bsp_load(void)
{
    if (nvstore_read(&g_nvstore) != 0) {
        g_save = (struct save) {
            .baud = (uint8_t)BSP_DEFAULT_BAUD,
            .return_delay_us = BSP_DEFAULT_RETURN_DELAY_US,
            .id = BSP_DEFAULT_ID
        };
    }
}

int32_t bsp_save(void)
{
    return nvstore_write(&g_nvstore);
}

void bsp_init(void)
{
    const struct nvstore_config config = {
        .bank1_addr = FLASH_STORAGE_BANK1_ADDR,
        .bank2_addr = FLASH_STORAGE_BANK2_ADDR,
        .bank_size = FLASH_STORAGE_PAGE_SIZE,
        .cache = &g_save,
        .cache_size = sizeof(g_save),
        .on_flash_erase = flash_erase,
        .on_flash_write = flash_write,
    };

    clock_init();
    systick_init();
    nvstore_init(&g_nvstore, &config);
    bsp_load();
    spi1_init();
    uart1_init(dynamixel_baud_rate((dynamixel_baud_t)g_save.baud));
    task_init(&g_task_handler);
}
