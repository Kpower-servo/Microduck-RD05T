/// @file spi1.c
/// @brief AT32M412 SPI1 implementation for PB405.01.

#include "spi1.h"

#include "board.h"

#define SPI1_POLL_LIMIT 100000U

static bool spi1_wait_flag(uint32_t flag, flag_status state)
{
    uint32_t remaining = SPI1_POLL_LIMIT;

    while (spi_i2s_flag_get(BOARD_SPI, flag) != state) {
        if (--remaining == 0U) {
            return false;
        }
    }
    return true;
}

void spi1_init(void)
{
    gpio_init_type gpio;
    spi_init_type spi;

    crm_periph_clock_enable(BOARD_SPI_GPIO_CLOCK, TRUE);
    crm_periph_clock_enable(BOARD_SPI_CLOCK, TRUE);

    gpio_default_para_init(&gpio);
    gpio.gpio_mode = GPIO_MODE_MUX;
    gpio.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio.gpio_pull = GPIO_PULL_DOWN;
    gpio.gpio_pins = BOARD_SPI_SCK_PIN;
    gpio_init(BOARD_SPI_GPIO, &gpio);
    gpio_pin_mux_config(BOARD_SPI_GPIO, BOARD_SPI_SCK_SOURCE, BOARD_SPI_GPIO_MUX);

    gpio.gpio_pull = GPIO_PULL_UP;
    gpio.gpio_pins = BOARD_SPI_MISO_PIN | BOARD_SPI_MOSI_PIN;
    gpio_init(BOARD_SPI_GPIO, &gpio);
    gpio_pin_mux_config(BOARD_SPI_GPIO, BOARD_SPI_MISO_SOURCE, BOARD_SPI_GPIO_MUX);
    gpio_pin_mux_config(BOARD_SPI_GPIO, BOARD_SPI_MOSI_SOURCE, BOARD_SPI_GPIO_MUX);

    gpio.gpio_mode = GPIO_MODE_OUTPUT;
    gpio.gpio_pull = GPIO_PULL_UP;
    gpio.gpio_pins = BOARD_BMI088_ACCEL_CS_PIN | BOARD_BMI088_GYRO_CS_PIN;
    gpio_init(BOARD_SPI_GPIO, &gpio);
    spi1_deselect();

    spi_default_para_init(&spi);
    spi.transmission_mode = SPI_TRANSMIT_FULL_DUPLEX;
    spi.master_slave_mode = SPI_MODE_MASTER;
    spi.mclk_freq_division = SPI_MCLK_DIV_32;
    spi.first_bit_transmission = SPI_FIRST_BIT_MSB;
    spi.frame_bit_num = SPI_FRAME_8BIT;
    spi.clock_polarity = SPI_CLOCK_POLARITY_LOW;
    spi.clock_phase = SPI_CLOCK_PHASE_1EDGE;
    spi.cs_mode_selection = SPI_CS_SOFTWARE_MODE;
    spi_init(BOARD_SPI, &spi);
    spi_enable(BOARD_SPI, TRUE);
}

void spi1_select(spi1_device_t device)
{
    spi1_deselect();
    if (device == SPI1_DEVICE_ACCEL) {
        gpio_bits_reset(BOARD_SPI_GPIO, BOARD_BMI088_ACCEL_CS_PIN);
    } else {
        gpio_bits_reset(BOARD_SPI_GPIO, BOARD_BMI088_GYRO_CS_PIN);
    }
}

void spi1_deselect(void)
{
    gpio_bits_set(BOARD_SPI_GPIO,
                  BOARD_BMI088_ACCEL_CS_PIN | BOARD_BMI088_GYRO_CS_PIN);
}

bool spi1_transfer(const uint8_t *tx, uint8_t *rx, size_t len)
{
    for (size_t i = 0U; i < len; ++i) {
        const uint8_t out = (tx != NULL) ? tx[i] : UINT8_C(0xFF);

        if (!spi1_wait_flag(SPI_I2S_TDBE_FLAG, SET)) {
            return false;
        }
        spi_i2s_data_transmit(BOARD_SPI, out);
        if (!spi1_wait_flag(SPI_I2S_RDBF_FLAG, SET)) {
            return false;
        }
        if (rx != NULL) {
            rx[i] = (uint8_t)spi_i2s_data_receive(BOARD_SPI);
        } else {
            (void)spi_i2s_data_receive(BOARD_SPI);
        }
    }

    return spi1_wait_flag(SPI_I2S_BF_FLAG, RESET);
}
