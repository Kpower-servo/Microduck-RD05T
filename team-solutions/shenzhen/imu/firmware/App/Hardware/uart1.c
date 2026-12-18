/// @file uart1.c
/// @brief AT32M412 USART1 DMA and 74LVC1G3157 direction-switch implementation.

#include "uart1.h"
#include "board.h"

#include <string.h>

/* U5 74LVC1G3157: high selects TX, low selects RX. */
#define SWITCH_TX gpio_bits_set(BOARD_SWITCH_GPIO, BOARD_SWITCH_PIN)
#define SWITCH_RX gpio_bits_reset(BOARD_SWITCH_GPIO, BOARD_SWITCH_PIN)

#define UART1_RX_BUFFER_SIZE 1024U
#define UART1_TX_BUFFER_SIZE 1024U
/* Ring indices wrap with a mask instead of a modulo, which needs a power of two. */
#define UART1_RX_MASK (UART1_RX_BUFFER_SIZE - 1U)
_Static_assert((UART1_RX_BUFFER_SIZE & UART1_RX_MASK) == 0U,
               "RX ring size must be a power of two");
#define UART1_RX_ERRORS (USART_ROERR_FLAG | USART_NERR_FLAG | USART_FERR_FLAG | USART_PERR_FLAG)

/* DMA receives while the cooperative scheduler services the IMU. No UART or
 * DMA interrupts are enabled. Drain at least once per 10 ms at 1 Mbps. */
static volatile uint8_t g_rx_buffer[UART1_RX_BUFFER_SIZE];
static uint32_t g_rx_read;
static uint8_t g_tx_buffer[UART1_TX_BUFFER_SIZE];
static bool g_tx_busy;

static void uart1_rx_dma_init(void)
{
    dma_init_type dma;

    crm_periph_clock_enable(CRM_DMA1_PERIPH_CLOCK, TRUE);
    dma_reset(BOARD_USART_RX_DMA);
    dma_default_para_init(&dma);
    dma.peripheral_base_addr = (uint32_t)&BOARD_USART->dt;
    dma.memory_base_addr = (uint32_t)g_rx_buffer;
    dma.direction = DMA_DIR_PERIPHERAL_TO_MEMORY;
    dma.buffer_size = UART1_RX_BUFFER_SIZE;
    dma.peripheral_inc_enable = FALSE;
    dma.memory_inc_enable = TRUE;
    dma.peripheral_data_width = DMA_PERIPHERAL_DATA_WIDTH_BYTE;
    dma.memory_data_width = DMA_MEMORY_DATA_WIDTH_BYTE;
    dma.loop_mode_enable = TRUE;
    dma.priority = DMA_PRIORITY_HIGH;
    dma_init(BOARD_USART_RX_DMA, &dma);
    dmamux_enable(DMA1, TRUE);
    dmamux_init(BOARD_USART_RX_DMAMUX, BOARD_USART_RX_DMA_REQUEST);
    dma_flag_clear(BOARD_USART_RX_DMA_FLAGS);
    g_rx_read = 0U;
    dma_channel_enable(BOARD_USART_RX_DMA, TRUE);
    usart_dma_receiver_enable(BOARD_USART, TRUE);
}

static void uart1_tx_dma_init(void)
{
    dma_init_type dma;

    dma_reset(BOARD_USART_TX_DMA);
    dma_default_para_init(&dma);
    dma.peripheral_base_addr = (uint32_t)&BOARD_USART->dt;
    dma.memory_base_addr = (uint32_t)g_tx_buffer;
    dma.direction = DMA_DIR_MEMORY_TO_PERIPHERAL;
    dma.memory_inc_enable = TRUE;
    dma.peripheral_data_width = DMA_PERIPHERAL_DATA_WIDTH_BYTE;
    dma.memory_data_width = DMA_MEMORY_DATA_WIDTH_BYTE;
    dma.priority = DMA_PRIORITY_HIGH;
    dma_init(BOARD_USART_TX_DMA, &dma);
    dmamux_init(BOARD_USART_TX_DMAMUX, BOARD_USART_TX_DMA_REQUEST);
    dma_flag_clear(BOARD_USART_TX_DMA_FLAGS);
    g_tx_busy = false;
    usart_dma_transmitter_enable(BOARD_USART, TRUE);
}

void uart1_init(uint32_t baudrate)
{
    gpio_init_type gpio;

    crm_periph_clock_enable(BOARD_USART_CLOCK, TRUE);
    crm_periph_clock_enable(BOARD_USART_GPIO_CLOCK, TRUE);

    SWITCH_RX;
    gpio_default_para_init(&gpio);
    gpio.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio.gpio_mode = GPIO_MODE_OUTPUT;
    gpio.gpio_pull = GPIO_PULL_DOWN;
    gpio.gpio_pins = BOARD_SWITCH_PIN;
    gpio_init(BOARD_SWITCH_GPIO, &gpio);

    gpio.gpio_mode = GPIO_MODE_MUX;
    gpio.gpio_pull = GPIO_PULL_NONE;
    gpio.gpio_pins = BOARD_USART_TX_PIN | BOARD_USART_RX_PIN;
    gpio_init(BOARD_USART_GPIO, &gpio);
    gpio_pin_mux_config(BOARD_USART_GPIO, BOARD_USART_TX_SOURCE, BOARD_USART_GPIO_MUX);
    gpio_pin_mux_config(BOARD_USART_GPIO, BOARD_USART_RX_SOURCE, BOARD_USART_GPIO_MUX);

    usart_init(BOARD_USART, baudrate, USART_DATA_8BITS, USART_STOP_1_BIT);
    usart_transmit_receive_pin_swap(BOARD_USART, TRUE);
    usart_parity_selection_config(BOARD_USART, USART_PARITY_NONE);
    usart_transmitter_enable(BOARD_USART, TRUE);
    usart_receiver_enable(BOARD_USART, TRUE);
    uart1_rx_dma_init();
    uart1_tx_dma_init();
    usart_enable(BOARD_USART, TRUE);
}

void uart1_set_baudrate(uint32_t baudrate)
{
    usart_enable(BOARD_USART, FALSE);
    usart_init(BOARD_USART, baudrate, USART_DATA_8BITS, USART_STOP_1_BIT);
    usart_enable(BOARD_USART, TRUE);
}

bool uart1_tx_busy(void)
{
    return g_tx_busy;
}

void uart1_write(const void *data, uint32_t len)
{
    if (g_tx_busy) {
        return;
    }

    (void)memcpy(g_tx_buffer, data, len);
    dma_data_number_set(BOARD_USART_TX_DMA, len);
    dma_flag_clear(BOARD_USART_TX_DMA_FLAGS);
    usart_flag_clear(BOARD_USART, USART_TDC_FLAG);
    SWITCH_TX;
    g_tx_busy = true;
    __DMB();
    dma_channel_enable(BOARD_USART_TX_DMA, TRUE);
}

uint32_t uart1_read(uint8_t *data, uint32_t max)
{
    uint32_t write;
    uint32_t length;

    if (g_tx_busy) {
        /* DMA completion only loads the last byte; TDC includes its stop bit. */
        if (dma_data_number_get(BOARD_USART_TX_DMA) != 0U ||
            usart_flag_get(BOARD_USART, USART_TDC_FLAG) == RESET) {
            return 0U;
        }
        dma_channel_enable(BOARD_USART_TX_DMA, FALSE);
        SWITCH_RX;
        g_tx_busy = false;
    }

    if (usart_flag_get(BOARD_USART, UART1_RX_ERRORS) != RESET) {
        usart_flag_clear(BOARD_USART, UART1_RX_ERRORS);
    }
    if (dma_flag_get(BOARD_USART_RX_DMA_ERROR) != RESET) {
        usart_dma_receiver_enable(BOARD_USART, FALSE);
        uart1_rx_dma_init();
        return 0U;
    }
    write = (UART1_RX_BUFFER_SIZE - dma_data_number_get(BOARD_USART_RX_DMA)) &
            UART1_RX_MASK;
    length = (write + UART1_RX_BUFFER_SIZE - g_rx_read) & UART1_RX_MASK;
    if (length > max) {
        length = max;
    }
    __DMB();
    for (uint32_t i = 0U; i < length; ++i) {
        data[i] = g_rx_buffer[g_rx_read];
        g_rx_read = (g_rx_read + 1U) & UART1_RX_MASK;
    }
    return length;
}
