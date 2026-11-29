/*
 * bus.h over the STM32 HAL. Platform-internal: only board.c includes it.
 * The context structures carry the HAL handle and pins, so the same code
 * serves any I2C/SPI instance that board_config.h names.
 */
#ifndef PLATFORM_BUS_HAL_H
#define PLATFORM_BUS_HAL_H

#include "bus.h"
#include "main.h"

typedef struct {
    I2C_HandleTypeDef *hi2c;
    uint32_t timeout_ms;
} bus_hal_i2c_t;

typedef struct {
    SPI_HandleTypeDef *hspi;
    GPIO_TypeDef *cs_port; /* chip select, active low, driven by software */
    uint16_t cs_pin;
    uint32_t timeout_ms;
} bus_hal_spi_t;

typedef struct {
    GPIO_TypeDef *port;
    uint16_t pin;
} bus_hal_gpio_t;

/* Fill the function pointers of a contract object and attach the context. */
void bus_hal_i2c_bind(i2c_bus_t *bus, bus_hal_i2c_t *ctx);
void bus_hal_spi_bind(spi_dev_t *dev, bus_hal_spi_t *ctx);
void bus_hal_gpio_bind(gpio_line_t *line, bus_hal_gpio_t *ctx);
void bus_hal_clock_bind(sys_clock_t *clk);

/* HAL status -> bus_status_t, table in docs/contracts.md, section 2. */
bus_status_t bus_hal_i2c_status(I2C_HandleTypeDef *hi2c, HAL_StatusTypeDef hal);
bus_status_t bus_hal_status(HAL_StatusTypeDef hal);

#endif /* PLATFORM_BUS_HAL_H */
