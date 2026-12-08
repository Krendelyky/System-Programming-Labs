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

/* Console receive ring: written by the interrupt only (head), read by the main
 * loop only (tail). One writer per index, so volatile is enough. */
static volatile uint8_t rx_ring[BOARD_CONSOLE_RX_SIZE];
static volatile uint32_t rx_head, rx_tail;
static volatile uint32_t rx_lost; /* ring full or hardware overrun */

void BOARD_CONSOLE_IRQHandler(void)
{
    USART_TypeDef *uart = BOARD_CONSOLE_UART->Instance;
    const uint32_t sr = uart->SR;
    if ((sr & (USART_SR_RXNE | USART_SR_ORE)) == 0U) {
        return;
    }
    const uint8_t byte = (uint8_t)uart->DR; /* reading DR clears RXNE and ORE */
    if ((sr & USART_SR_ORE) != 0U) {
        rx_lost++;
    }
    if ((sr & USART_SR_RXNE) != 0U) {
        const uint32_t next = (rx_head + 1U) % BOARD_CONSOLE_RX_SIZE;
        if (next == rx_tail) {
            rx_lost++;
        } else {
            rx_ring[rx_head] = byte;
            rx_head = next;
        }
    }
}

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

    __HAL_UART_ENABLE_IT(BOARD_CONSOLE_UART, UART_IT_RXNE);
    HAL_NVIC_SetPriority(BOARD_CONSOLE_IRQn, BOARD_CONSOLE_IRQ_PRIORITY, 0);
    HAL_NVIC_EnableIRQ(BOARD_CONSOLE_IRQn);
}

const i2c_bus_t *board_i2c_sensors(void)
{
    return &i2c_sensors;
}

static void i2c_half_bit(void)
{
    const uint64_t until = board_micros() + BOARD_I2C_HALF_BIT_US;
    while (board_micros() <= until) {
    }
}

static void i2c_drive(uint16_t pin, GPIO_PinState level)
{
    HAL_GPIO_WritePin(BOARD_I2C_PORT, pin, level);
    i2c_half_bit();
}

/*
 * A slave interrupted in the middle of a byte keeps SDA low until it has been
 * clocked to the end of it, and no reset of our peripheral gives it clocks.
 * Up to nine SCL pulses by hand, then a STOP.
 */
static void i2c_release_bus(void)
{
    GPIO_InitTypeDef pins = {
        .Pin = BOARD_I2C_SCL_PIN | BOARD_I2C_SDA_PIN,
        .Mode = GPIO_MODE_OUTPUT_OD,
        .Pull = GPIO_NOPULL, /* the pull-ups are on the sensor board */
        .Speed = GPIO_SPEED_FREQ_LOW,
    };
    BOARD_I2C_PORT_CLK_ENABLE();
    HAL_GPIO_WritePin(BOARD_I2C_PORT, pins.Pin, GPIO_PIN_SET);
    HAL_GPIO_Init(BOARD_I2C_PORT, &pins);
    i2c_half_bit();
    for (int i = 0; i < 9; i++) {
        if (HAL_GPIO_ReadPin(BOARD_I2C_PORT, BOARD_I2C_SDA_PIN) == GPIO_PIN_SET) {
            break;
        }
        i2c_drive(BOARD_I2C_SCL_PIN, GPIO_PIN_RESET);
        i2c_drive(BOARD_I2C_SCL_PIN, GPIO_PIN_SET);
    }
    i2c_drive(BOARD_I2C_SCL_PIN, GPIO_PIN_RESET);
    i2c_drive(BOARD_I2C_SDA_PIN, GPIO_PIN_RESET);
    i2c_drive(BOARD_I2C_SCL_PIN, GPIO_PIN_SET);
    i2c_drive(BOARD_I2C_SDA_PIN, GPIO_PIN_SET); /* STOP */
}

bus_status_t board_i2c_sensors_reset(void)
{
    (void)HAL_I2C_DeInit(BOARD_I2C_SENSORS);
    i2c_release_bus();
    /* HAL_I2C_Init gives the pins back to the peripheral and resets it. */
    return bus_hal_status(HAL_I2C_Init(BOARD_I2C_SENSORS));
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
    const uint32_t start = HAL_GetTick();
    while (rx_tail == rx_head) {
        if (HAL_GetTick() - start >= timeout_ms) {
            return -1;
        }
    }
    const uint8_t byte = rx_ring[rx_tail];
    rx_tail = (rx_tail + 1U) % BOARD_CONSOLE_RX_SIZE;
    return byte;
}

uint32_t board_console_overflows(void)
{
    return rx_lost;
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
