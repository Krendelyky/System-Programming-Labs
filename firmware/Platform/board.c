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

uint64_t board_micros(void)
{
    uint32_t ms, ticks;
    /* The tick may advance between the two reads: repeat until both match. */
    do {
        ms = HAL_GetTick();
        ticks = SysTick->VAL; /* counts down from LOAD to 0 in one millisecond */
    } while (ms != HAL_GetTick());
    return (uint64_t)ms * 1000U + (SysTick->LOAD - ticks) / (SystemCoreClock / 1000000U);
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

bus_status_t board_camera_capture(uint8_t *frame, size_t len)
{
    (void)frame;
    (void)len;
    return BUS_ERR_IO; /* the pixel read-out over GPIOC is not written yet */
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

int board_console_getc(uint32_t timeout_ms)
{
    uint8_t c;
    if (HAL_UART_Receive(BOARD_CONSOLE_UART, &c, 1, timeout_ms) != HAL_OK) {
        return -1;
    }
    return c;
}

bus_status_t board_spi_flash_set_clock_div(uint16_t div)
{
    static const struct {
        uint16_t div;
        uint32_t prescaler;
    } table[] = {
        { 2, SPI_BAUDRATEPRESCALER_2 },     { 4, SPI_BAUDRATEPRESCALER_4 },
        { 8, SPI_BAUDRATEPRESCALER_8 },     { 16, SPI_BAUDRATEPRESCALER_16 },
        { 32, SPI_BAUDRATEPRESCALER_32 },   { 64, SPI_BAUDRATEPRESCALER_64 },
        { 128, SPI_BAUDRATEPRESCALER_128 }, { 256, SPI_BAUDRATEPRESCALER_256 },
    };
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (table[i].div == div) {
            BOARD_SPI_FLASH->Init.BaudRatePrescaler = table[i].prescaler;
            return bus_hal_status(HAL_SPI_Init(BOARD_SPI_FLASH));
        }
    }
    return BUS_ERR_PARAM;
}
