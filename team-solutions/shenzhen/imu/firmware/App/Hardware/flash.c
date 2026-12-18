/// @file flash.c
/// @brief AT32 Flash erase and programming operations.
#include "flash.h"

#include <errno.h>
#include <string.h>
#include "at32m412_416_flash.h"

int32_t flash_erase(uintptr_t addr, uint32_t len)
{
    flash_status_type status;
    (void)len; /* Each configured bank is exactly one hardware erase page. */

    flash_unlock();
    flash_flag_clear(FLASH_ODF_FLAG | FLASH_PRGMERR_FLAG | FLASH_EPPERR_FLAG);
    status = flash_sector_erase(addr);
    flash_lock();
    return status == FLASH_OPERATE_DONE ? 0 : ENODEV;
}

int32_t flash_write(uintptr_t addr, const uint8_t *data, uint32_t len)
{
    flash_status_type status = FLASH_OPERATE_DONE;

    flash_unlock();
    flash_flag_clear(FLASH_ODF_FLAG | FLASH_PRGMERR_FLAG | FLASH_EPPERR_FLAG);
    while (len != 0U) {
        uint32_t word = UINT32_MAX;
        const uint32_t count = len < sizeof(word) ? len : sizeof(word);

        /* Cache and packed nvstore metadata need not be aligned. Pad only the
         * last payload word; the metadata tail starts on a word boundary. */
        (void)memcpy(&word, data, count);
        status = flash_word_program(addr, word);
        if (status != FLASH_OPERATE_DONE) {
            break;
        }
        addr += sizeof(word);
        data += count;
        len -= count;
    }
    flash_lock();
    return status == FLASH_OPERATE_DONE ? 0 : ENODEV;
}
