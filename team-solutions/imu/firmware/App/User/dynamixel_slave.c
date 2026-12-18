/// @file dynamixel_slave.c
/// @brief Foreground-polled USART1 protocol adapter and BMI088 control table.
///
/// The component parses and schedules packets; this file only maps the control
/// table to the live state. Read copies the requested slice; persisted settings
/// become active in on_step after the old-configuration reply is sent.

#include "dynamixel_slave.h"

#include <stddef.h>
#include <string.h>

#include "bsp.h"
#include "uart1.h"
#include "dynamixel.h"

/* Control-table addresses 7..9 hold the writable communication settings. */
#define REG_ID 7U
#define REG_BAUD 8U
#define REG_RDT 9U
#define REG_PROTOCOL 13U

static struct dynamixel g_dynamixel;

/// @brief Fill the requested control-table range; report errors with sensor Alert.
/// @param self [in,out] DYNAMIXEL instance without callback re-entry.
/// @param request [in] Validated read request with writable output storage.
/// @return Alert-only when the range is fully initialized, otherwise a protocol error.
static error_t dynamixel_slave_on_read(dynamixel_t self,const struct dynamixel_read *request)
{
    (void)self;
    if (request->addr > sizeof(g_table))
    {
        return DYNAMIXEL_ERROR_DATA_RANGE;
    }
    if (request->addr + request->length > sizeof(g_table))
    {
        return DYNAMIXEL_ERROR_DATA_RANGE;
    }
    (void)memcpy(request->data, (const uint8_t *)&g_table + request->addr,
                 request->length);
    return 0;
}

/// @brief Validate and persist communication writes; defer runtime changes to on_step.
/// @param self [in,out] DYNAMIXEL instance without callback re-entry.
/// @param request [in] Validated write request borrowed during this callback.
/// @return Raw DYNAMIXEL status, including the current sensor Alert.
static error_t dynamixel_slave_on_write(dynamixel_t self,const struct dynamixel_write *request)
{
    struct
    {
        uint8_t id;
        uint8_t baud;
        uint8_t return_delay;
    } settings = {
        .id = g_save.id,
        .baud = (uint8_t)g_save.baud,
        .return_delay = g_save.return_delay_us >> 1};
    struct save config;
    const struct save saved = g_save;

    if (request->addr > sizeof(g_table) ||
        request->length > sizeof(g_table) - request->addr)
    {
        return DYNAMIXEL_ERROR_DATA_RANGE;
    }
    if (request->length == 0U)
    {
        return DYNAMIXEL_ERROR_DATA_LENGTH;
    }
    if (request->reg ||
        ((self->instruction != DYNAMIXEL_INST_WRITE) &&
         (self->instruction != DYNAMIXEL_INST_SYNC_WRITE) &&
         (self->instruction != DYNAMIXEL_INST_BULK_WRITE)))
    {
        return DYNAMIXEL_ERROR_ACCESS;
    }
    if ((request->addr == REG_PROTOCOL) && (request->length == 1U))
    {
        return DYNAMIXEL_ERROR_NONE;
    }
    if (request->addr < REG_ID || request->addr > REG_RDT ||
        request->length > REG_RDT + 1U - request->addr)
    {
        return DYNAMIXEL_ERROR_ACCESS;
    }

    (void)memcpy((uint8_t *)&settings + (request->addr - REG_ID),
                 request->data, request->length);

    if (settings.id > DYNAMIXEL_ID_MAX ||
        settings.baud >= DYNAMIXEL_BAUD_RATE_COUNT ||
        settings.return_delay > 254U)
    {
        return DYNAMIXEL_ERROR_DATA_RANGE;
    }

    config.id = settings.id;
    config.baud = (dynamixel_baud_t)settings.baud;
    config.return_delay_us = (uint32_t)settings.return_delay * 2U;
    if (config.id == g_save.id && config.baud == g_save.baud &&
        config.return_delay_us == g_save.return_delay_us)
    {
        return DYNAMIXEL_ERROR_NONE;
    }

    g_save = config;
    if (bsp_save() != 0)
    {
        g_save = saved;
        return DYNAMIXEL_ERROR_RESULT_FAIL;
    }

    return DYNAMIXEL_ERROR_NONE;
}

/// @brief Apply saved communication settings after the previous reply finishes.
static void dynamixel_slave_apply_saved_config(void)
{
    const struct dynamixel_config current = g_dynamixel.config;
    struct dynamixel_config config = current;
    const bool baud_changed = current.baud != g_save.baud;

    config.id = g_save.id;
    config.baud = g_save.baud;
    config.return_delay_us = g_save.return_delay_us;
    if (dynamixel_init(&g_dynamixel, &config) != 0)
    {
        return;
    }

    g_table.id = g_save.id;
    g_table.baud = (uint8_t)g_save.baud;
    g_table.return_delay = (uint8_t)(g_save.return_delay_us / 2U);

    if (baud_changed)
    {
        uart1_set_baudrate(dynamixel_baud_rate(config.baud));
    }
}

/// @brief Reject control instructions; a pure sensor has no action to perform.
/// @details Covers Action, Factory Reset, Reboot, Clear and Control Table
///          Backup. Replying Instruction Error tells the master "unsupported"
///          immediately, instead of leaving it waiting for a timeout.
static error_t dynamixel_slave_on_control(dynamixel_t self,
                                          dynamixel_instruction_t instruction,
                                          const void *data, uint16_t len)
{
    (void)self;
    (void)instruction;
    (void)data;
    (void)len;
    return DYNAMIXEL_ERROR_INSTRUCTION;
}

/// @brief Advance timing and feed newly received UART bytes from the foreground loop.
/// @param elapsed_us [in] Elapsed time in microseconds.
void dynamixel_slave_step(uint32_t elapsed_us)
{
    uint8_t data[64];
    uint32_t length;
    length = uart1_read(data, sizeof(data));
    dynamixel_on_step(&g_dynamixel, elapsed_us);
    if ((g_dynamixel.config.id != g_save.id ||
         g_dynamixel.config.baud != g_save.baud ||
         g_dynamixel.config.return_delay_us != g_save.return_delay_us) &&
        !g_dynamixel.pending && !uart1_tx_busy())
    {
        dynamixel_slave_apply_saved_config();
    }
    dynamixel_on_recv(&g_dynamixel, data, length);
}

void dynamixel_slave_init(void)
{
    const struct dynamixel_config config = {
        .id = g_save.id,
        .model_number = 0x04B0U,
        .firmware_version = 1U,
        .timeout = 3000U,
        .baud = g_save.baud,
        .return_delay_us = g_save.return_delay_us,
        .on_send = uart1_write,
        .on_read = dynamixel_slave_on_read,
        .on_write = dynamixel_slave_on_write,
        .on_control = dynamixel_slave_on_control};
    dynamixel_init(&g_dynamixel, &config);
    g_table.id = g_save.id;
    g_table.baud = g_save.baud;
    g_table.return_delay = (uint8_t)(g_save.return_delay_us >> 1U);
    g_table.protocol = 2U;
    task_cycle_register(&g_task_handler, dynamixel_slave_step, 0U);

}
