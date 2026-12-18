/// @file flash.h
/// @brief AT32M412CBT7 Flash erase and programming interface.
#ifndef APP_FLASH_H
#define APP_FLASH_H

#include <stdint.h>

/* AT32M412 official flash_write_read example: SECTOR_SIZE = 1024 bytes.
 * Reserve both pages in the linker: application Flash ends at 0x0801F800.
 * Each nvstore bank reserves its final 8 bytes for sequence and CRC metadata. */
#define FLASH_STORAGE_PAGE_SIZE UINT32_C(1024)
#define FLASH_STORAGE_MAX_SIZE  (FLASH_STORAGE_PAGE_SIZE - UINT32_C(8))
#ifndef FLASH_STORAGE_BANK1_ADDR
#define FLASH_STORAGE_BANK1_ADDR UINT32_C(0x0801F800)
#endif
#ifndef FLASH_STORAGE_BANK2_ADDR
#define FLASH_STORAGE_BANK2_ADDR UINT32_C(0x0801FC00)
#endif

/// @brief Erase one aligned Flash page; len must be FLASH_STORAGE_PAGE_SIZE.
/// @return 0 on success, ENODEV on a hardware error.
int32_t flash_erase(uintptr_t addr, uint32_t len);

/// @brief Program bytes at a word-aligned address in erased Flash.
/// @details Pads the final word with 0xFF when len is not a multiple of four.
/// @return 0 on success, ENODEV on a hardware error.
int32_t flash_write(uintptr_t addr, const uint8_t *data, uint32_t len);

#endif
