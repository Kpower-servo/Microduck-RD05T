#ifndef _OTA_CONFIG_H_
#define _OTA_CONFIG_H_

#define OTA_ASSERT_MODE_NONE 0U
#define OTA_ASSERT_MODE_RETURN 1U
#define OTA_ASSERT_MODE_LOOP 2U

#ifndef OTA_ASSERT_MODE
#define OTA_ASSERT_MODE OTA_ASSERT_MODE_RETURN
#endif

#ifndef OTA_FLASH_ALIGNMENT_DEFAULT
#define OTA_FLASH_ALIGNMENT_DEFAULT 4U
#endif

#if (OTA_FLASH_ALIGNMENT_DEFAULT == 0U) || \
    ((OTA_FLASH_ALIGNMENT_DEFAULT & (OTA_FLASH_ALIGNMENT_DEFAULT - 1U)) != 0U)
#error "OTA_FLASH_ALIGNMENT_DEFAULT must be a positive power of two."
#endif

#if OTA_ASSERT_MODE == OTA_ASSERT_MODE_LOOP
#define OTA_ASSERT(cond, err) \
    do                        \
    {                         \
        if (!(cond))          \
        {                     \
            while (1)         \
            {                 \
                ;             \
            }                 \
        }                     \
    } while (0)
#elif OTA_ASSERT_MODE == OTA_ASSERT_MODE_RETURN
#define OTA_ASSERT(cond, err) \
    do                        \
    {                         \
        if (!(cond))          \
        {                     \
            return (err);     \
        }                     \
    } while (0)
#elif OTA_ASSERT_MODE == OTA_ASSERT_MODE_NONE
#define OTA_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported OTA_ASSERT_MODE"
#endif

#endif /* _OTA_CONFIG_H_ */
