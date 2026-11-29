/*
 * board.h implemented for the LR2 stand. Every pin and handle comes from
 * board_config.h; this file only wires them to the bus contract objects.
 */
#include "board.h"

#include "board_config.h"
#include "bus_hal.h"

static bus_hal_i2c_t i2c_sensors_ctx = {
    .hi2c = BOARD_I2C_SENSORS,
    .timeout_ms = BOARD_I2C_TIMEOUT_MS,
};

static bus_hal_spi_t spi_flash_ctx = {
    .hspi = BOARD_SPI_FLASH,
    .cs_port = BOARD_FLASH_CS_PORT,
    .cs_pin = BOARD_FLASH_CS_PIN,
    .timeout_ms = BOARD_SPI_TIMEOUT_MS,
};

static bus_hal_gpio_t cam_reset_ctx = { BOARD_CAM_RESET_PORT, BOARD_CAM_RESET_PIN };
static bus_hal_gpio_t cam_pwdn_ctx = { BOARD_CAM_PWDN_PORT, BOARD_CAM_PWDN_PIN };
static bus_hal_gpio_t dbg_marker_ctx = { BOARD_DBG_MARKER_PORT, BOARD_DBG_MARKER_PIN };

static i2c_bus_t i2c_sensors;
static spi_dev_t spi_flash;
static sys_clock_t clock_ms;
static gpio_line_t cam_reset;
static gpio_line_t cam_pwdn;
static gpio_line_t dbg_marker;

void board_init(void)
{
    bus_hal_i2c_bind(&i2c_sensors, &i2c_sensors_ctx);
    bus_hal_spi_bind(&spi_flash, &spi_flash_ctx);
    bus_hal_clock_bind(&clock_ms);
    bus_hal_gpio_bind(&cam_reset, &cam_reset_ctx);
    bus_hal_gpio_bind(&cam_pwdn, &cam_pwdn_ctx);
    bus_hal_gpio_bind(&dbg_marker, &dbg_marker_ctx);

    /* CubeMX sets these levels too; repeat them so board_init() alone defines
     * a safe state: flash deselected, marker low. */
    HAL_GPIO_WritePin(BOARD_FLASH_CS_PORT, BOARD_FLASH_CS_PIN, GPIO_PIN_SET);
    HAL_GPIO_WritePin(BOARD_DBG_MARKER_PORT, BOARD_DBG_MARKER_PIN, GPIO_PIN_RESET);
}

const i2c_bus_t *board_i2c_sensors(void)
{
    return &i2c_sensors;
}

const spi_dev_t *board_spi_flash(void)
{
    return &spi_flash;
}

const sys_clock_t *board_clock(void)
{
    return &clock_ms;
}

const gpio_line_t *board_cam_reset(void)
{
    return &cam_reset;
}

const gpio_line_t *board_cam_pwdn(void)
{
    return &cam_pwdn;
}

const gpio_line_t *board_debug_marker(void)
{
    return &dbg_marker;
}

void board_console_write(const char *buf, size_t len)
{
    /* Long writes go out in chunks: the HAL length is 16-bit. */
    while (len > 0U) {
        uint16_t chunk = len > UINT16_MAX ? UINT16_MAX : (uint16_t)len;
        (void)HAL_UART_Transmit(BOARD_CONSOLE_UART, (const uint8_t *)buf, chunk, HAL_MAX_DELAY);
        buf += chunk;
        len -= chunk;
    }
}
