/* bus.h implemented over the STM32 HAL. */
#include "platform.h"

#include "board.h"

static dev_status_t i2c_status(I2C_HandleTypeDef *hi2c, HAL_StatusTypeDef hal)
{
    if (hal == HAL_OK) {
        return DEV_OK;
    }
    if (hal == HAL_BUSY || hal == HAL_TIMEOUT) {
        return DEV_ERR_TIMEOUT;
    }

    uint32_t error = HAL_I2C_GetError(hi2c);
    if ((error & HAL_I2C_ERROR_AF) != 0U) {
        return DEV_ERR_NACK;
    }
    if ((error & HAL_I2C_ERROR_TIMEOUT) != 0U) {
        return DEV_ERR_TIMEOUT;
    }
    return DEV_ERR_IO;
}

static dev_status_t spi_status(HAL_StatusTypeDef hal)
{
    if (hal == HAL_OK) {
        return DEV_OK;
    }
    return (hal == HAL_BUSY || hal == HAL_TIMEOUT) ? DEV_ERR_TIMEOUT : DEV_ERR_IO;
}

static dev_status_t i2c_write(void *ctx, uint8_t addr, const uint8_t *data, size_t len)
{
    I2C_HandleTypeDef *hi2c = ctx;
    if (len > UINT16_MAX) {
        return DEV_ERR_ARG;
    }
    /* HAL takes a non-const pointer but does not modify transmit buffers. */
    return i2c_status(hi2c, HAL_I2C_Master_Transmit(hi2c, (uint16_t)(addr << 1),
                                                    (uint8_t *)data, (uint16_t)len,
                                                    BOARD_BUS_TIMEOUT_MS));
}

static dev_status_t i2c_read(void *ctx, uint8_t addr, uint8_t *data, size_t len)
{
    I2C_HandleTypeDef *hi2c = ctx;
    if (len > UINT16_MAX) {
        return DEV_ERR_ARG;
    }
    return i2c_status(hi2c, HAL_I2C_Master_Receive(hi2c, (uint16_t)(addr << 1), data,
                                                   (uint16_t)len, BOARD_BUS_TIMEOUT_MS));
}

static dev_status_t i2c_read_reg(void *ctx, uint8_t addr, uint8_t reg, uint8_t *data,
                                 size_t len)
{
    I2C_HandleTypeDef *hi2c = ctx;
    if (len > UINT16_MAX) {
        return DEV_ERR_ARG;
    }
    return i2c_status(hi2c, HAL_I2C_Mem_Read(hi2c, (uint16_t)(addr << 1), reg,
                                             I2C_MEMADD_SIZE_8BIT, data, (uint16_t)len,
                                             BOARD_BUS_TIMEOUT_MS));
}

static void flash_select(void *ctx)
{
    (void)ctx;
    HAL_GPIO_WritePin(BOARD_FLASH_CS_PORT, BOARD_FLASH_CS_PIN, GPIO_PIN_RESET);
}

static void flash_deselect(void *ctx)
{
    (void)ctx;
    HAL_GPIO_WritePin(BOARD_FLASH_CS_PORT, BOARD_FLASH_CS_PIN, GPIO_PIN_SET);
}

static dev_status_t spi_write(void *ctx, const uint8_t *data, size_t len)
{
    if (len > UINT16_MAX) {
        return DEV_ERR_ARG;
    }
    return spi_status(HAL_SPI_Transmit(ctx, (uint8_t *)data, (uint16_t)len,
                                       BOARD_BUS_TIMEOUT_MS));
}

static dev_status_t spi_read(void *ctx, uint8_t *data, size_t len)
{
    if (len > UINT16_MAX) {
        return DEV_ERR_ARG;
    }
    return spi_status(HAL_SPI_Receive(ctx, data, (uint16_t)len, BOARD_BUS_TIMEOUT_MS));
}

static void delay_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    HAL_Delay(ms);
}

void platform_init(void)
{
    /* CubeMX leaves the pin low after reset; chip select must idle high. */
    flash_deselect(NULL);
}

const i2c_bus_t *platform_i2c(void)
{
    static i2c_bus_t bus = {
        .write = i2c_write,
        .read = i2c_read,
        .read_reg = i2c_read_reg,
    };
    bus.ctx = BOARD_I2C;
    return &bus;
}

const spi_bus_t *platform_flash_spi(void)
{
    static spi_bus_t bus = {
        .select = flash_select,
        .deselect = flash_deselect,
        .write = spi_write,
        .read = spi_read,
    };
    bus.ctx = BOARD_FLASH_SPI;
    return &bus;
}

const delay_if_t *platform_delay(void)
{
    static const delay_if_t delay = { .ctx = NULL, .delay_ms = delay_ms };
    return &delay;
}
