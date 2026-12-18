#ifndef _CANOPEN_CONFIG_H_
#define _CANOPEN_CONFIG_H_

#define CANOPEN_ASSERT_MODE_NONE 0U
#define CANOPEN_ASSERT_MODE_RETURN 1U
#define CANOPEN_ASSERT_MODE_LOOP 2U

#ifndef CANOPEN_ASSERT_MODE
#define CANOPEN_ASSERT_MODE CANOPEN_ASSERT_MODE_RETURN
#endif

#ifndef CANOPEN_SLAVE_SDO_SERVER_MAX
#define CANOPEN_SLAVE_SDO_SERVER_MAX 1U
#endif

#ifndef CANOPEN_MASTER_SDO_CLIENT_MAX
#define CANOPEN_MASTER_SDO_CLIENT_MAX 4U
#endif

#ifndef CANOPEN_SLAVE_TPDO_MAX
#define CANOPEN_SLAVE_TPDO_MAX 4U
#endif

#ifndef CANOPEN_SLAVE_RPDO_MAX
#define CANOPEN_SLAVE_RPDO_MAX 4U
#endif

#ifndef CANOPEN_MASTER_TPDO_MAX
#define CANOPEN_MASTER_TPDO_MAX 4U
#endif

#ifndef CANOPEN_MASTER_RPDO_MAX
#define CANOPEN_MASTER_RPDO_MAX 4U
#endif

#ifndef CANOPEN_PDO_MAPPING_MAX
#define CANOPEN_PDO_MAPPING_MAX 8U
#endif

#ifndef CANOPEN_HEARTBEAT_CONSUMER_MAX
#define CANOPEN_HEARTBEAT_CONSUMER_MAX 8U
#endif

#ifndef CANOPEN_GUARDING_CONSUMER_MAX
#define CANOPEN_GUARDING_CONSUMER_MAX 8U
#endif

#ifndef CANOPEN_EMCY_CONSUMER_MAX
#define CANOPEN_EMCY_CONSUMER_MAX 8U
#endif

#ifndef CANOPEN_EMCY_HISTORY_MAX
#define CANOPEN_EMCY_HISTORY_MAX 16U
#endif

#ifndef CANOPEN_SDO_BLOCK_SIZE_MAX
#define CANOPEN_SDO_BLOCK_SIZE_MAX 127U
#endif

#ifndef CANOPEN_SDO_TIMEOUT_MS
#define CANOPEN_SDO_TIMEOUT_MS 1000U
#endif

#ifndef CANOPEN_ENABLE_305
#define CANOPEN_ENABLE_305 0U
#endif

#ifndef CANOPEN_ENABLE_402
#define CANOPEN_ENABLE_402 0U
#endif

#ifndef CANOPEN_ENABLE_302
#define CANOPEN_ENABLE_302 0U
#endif

#ifndef CANOPEN_ENABLE_401
#define CANOPEN_ENABLE_401 0U
#endif

#ifndef CANOPEN_ENABLE_406
#define CANOPEN_ENABLE_406 0U
#endif

#ifndef CANOPEN_ENABLE_304
#define CANOPEN_ENABLE_304 0U
#endif

#if (CANOPEN_SLAVE_SDO_SERVER_MAX < 1U) || \
    (CANOPEN_SLAVE_SDO_SERVER_MAX > 128U)
#error "CANOPEN_SLAVE_SDO_SERVER_MAX must be in the range 1..128"
#endif

#if CANOPEN_MASTER_SDO_CLIENT_MAX > 128U
#error "CANOPEN_MASTER_SDO_CLIENT_MAX must be in the range 0..128"
#endif

#if CANOPEN_SLAVE_TPDO_MAX > 512U || CANOPEN_SLAVE_RPDO_MAX > 512U || \
    CANOPEN_MASTER_TPDO_MAX > 512U || CANOPEN_MASTER_RPDO_MAX > 512U
#error "CANopen PDO counts must be in the range 0..512"
#endif

#if (CANOPEN_PDO_MAPPING_MAX < 1U) || (CANOPEN_PDO_MAPPING_MAX > 64U)
#error "CANOPEN_PDO_MAPPING_MAX must be in the range 1..64"
#endif

#if CANOPEN_HEARTBEAT_CONSUMER_MAX > 127U
#error "CANOPEN_HEARTBEAT_CONSUMER_MAX must be in the range 0..127"
#endif

#if CANOPEN_GUARDING_CONSUMER_MAX > 127U
#error "CANOPEN_GUARDING_CONSUMER_MAX must be in the range 0..127"
#endif

#if CANOPEN_EMCY_CONSUMER_MAX > 127U
#error "CANOPEN_EMCY_CONSUMER_MAX must be in the range 0..127"
#endif

#if CANOPEN_EMCY_HISTORY_MAX > 254U
#error "CANOPEN_EMCY_HISTORY_MAX must be in the range 0..254"
#endif

#if (CANOPEN_SDO_BLOCK_SIZE_MAX < 1U) || (CANOPEN_SDO_BLOCK_SIZE_MAX > 127U)
#error "CANOPEN_SDO_BLOCK_SIZE_MAX must be in the range 1..127"
#endif

#if CANOPEN_SDO_TIMEOUT_MS > 65535U
#error "CANOPEN_SDO_TIMEOUT_MS must fit in uint16_t"
#endif

#if CANOPEN_ASSERT_MODE == CANOPEN_ASSERT_MODE_LOOP
#define CANOPEN_ASSERT(cond, err) \
    do                            \
    {                             \
        if (!(cond))              \
        {                         \
            while (1)             \
            {                     \
                ;                 \
            }                     \
        }                         \
    } while (0)
#elif CANOPEN_ASSERT_MODE == CANOPEN_ASSERT_MODE_RETURN
#define CANOPEN_ASSERT(cond, err) \
    do                            \
    {                             \
        if (!(cond))              \
        {                         \
            return (err);         \
        }                         \
    } while (0)
#elif CANOPEN_ASSERT_MODE == CANOPEN_ASSERT_MODE_NONE
#define CANOPEN_ASSERT(cond, err) ((void)0)
#else
#error "Unsupported CANOPEN_ASSERT_MODE"
#endif

#endif /* _CANOPEN_CONFIG_H_ */
