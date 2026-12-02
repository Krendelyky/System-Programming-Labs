/* bus.h implemented over the STM32 HAL (blocking calls, no DMA). */
#include "bus_hal.h"

#include <string.h>

/* ----------------------------------------------------------- status map */
bus_status_t bus_hal_status(HAL_StatusTypeDef hal)
{
    switch (hal) {
    case HAL_OK:      return BUS_OK;
    case HAL_TIMEOUT: return BUS_ERR_TIMEOUT;
    case HAL_BUSY:    return BUS_ERR_BUSY;
    default:          return BUS_ERR_IO;
    }
}

bus_status_t bus_hal_i2c_status(I2C_HandleTypeDef *hi2c, HAL_StatusTypeDef hal)
{
    if (hal == HAL_ERROR && (HAL_I2C_GetError(hi2c) & HAL_I2C_ERROR_AF) != 0U) {
        return BUS_ERR_NACK;
    }
    return bus_hal_status(hal);
}

/* ------------------------------------------------------------------- I2C */
static bus_status_t i2c_write(void *ctx, uint8_t addr7, const uint8_t *tx, size_t n)
{
    bus_hal_i2c_t *c = ctx;
    if (tx == NULL || n == 0U || n > UINT16_MAX || addr7 > 0x7FU) {
        return BUS_ERR_PARAM;
    }
    /* HAL takes a non-const pointer but does not modify transmit buffers. */
    HAL_StatusTypeDef hal = HAL_I2C_Master_Transmit(c->hi2c, (uint16_t)(addr7 << 1),
                                                    (uint8_t *)tx, (uint16_t)n, c->timeout_ms);
    return bus_hal_i2c_status(c->hi2c, hal);
}

static bus_status_t i2c_read(void *ctx, uint8_t addr7, uint8_t *rx, size_t n)
{
    bus_hal_i2c_t *c = ctx;
    if (rx == NULL || n == 0U || n > UINT16_MAX || addr7 > 0x7FU) {
        return BUS_ERR_PARAM;
    }
    HAL_StatusTypeDef hal = HAL_I2C_Master_Receive(c->hi2c, (uint16_t)(addr7 << 1), rx,
                                                   (uint16_t)n, c->timeout_ms);
    return bus_hal_i2c_status(c->hi2c, hal);
}

/*
 * START, addr+W, tx, repeated START, addr+R, rx, STOP.
 * HAL_I2C_Mem_Read produces exactly this frame for a 1- or 2-byte register
 * address, which covers every device on the stand.
 */
static bus_status_t i2c_write_read(void *ctx, uint8_t addr7, const uint8_t *tx, size_t ntx,
                                   uint8_t *rx, size_t nrx)
{
    bus_hal_i2c_t *c = ctx;
    if (tx == NULL || rx == NULL || ntx == 0U || ntx > 2U || nrx == 0U || nrx > UINT16_MAX ||
        addr7 > 0x7FU) {
        return BUS_ERR_PARAM;
    }
    uint16_t mem = (ntx == 1U) ? tx[0] : (uint16_t)(((uint16_t)tx[0] << 8) | tx[1]);
    uint16_t mem_size = (ntx == 1U) ? I2C_MEMADD_SIZE_8BIT : I2C_MEMADD_SIZE_16BIT;
    HAL_StatusTypeDef hal = HAL_I2C_Mem_Read(c->hi2c, (uint16_t)(addr7 << 1), mem, mem_size,
                                             rx, (uint16_t)nrx, c->timeout_ms);
    return bus_hal_i2c_status(c->hi2c, hal);
}

void bus_hal_i2c_bind(i2c_bus_t *bus, bus_hal_i2c_t *ctx)
{
    bus->write = i2c_write;
    bus->read = i2c_read;
    bus->write_read = i2c_write_read;
    bus->ctx = ctx;
}

/* ------------------------------------------------------------------- SPI */
/* tx == NULL && rx == NULL: clock out 0xFF from this buffer and drop the reply. */
static const uint8_t dummy_ff[16] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
};

static HAL_StatusTypeDef spi_segment(const bus_hal_spi_t *c, const spi_seg_t *s)
{
    uint16_t len = (uint16_t)s->len;
    if (s->tx != NULL && s->rx != NULL) {
        return HAL_SPI_TransmitReceive(c->hspi, (uint8_t *)s->tx, s->rx, len, c->timeout_ms);
    }
    if (s->tx != NULL) {
        return HAL_SPI_Transmit(c->hspi, (uint8_t *)s->tx, len, c->timeout_ms);
    }
    if (s->rx != NULL) {
        /* Contract: a read clocks out 0xFF. The same buffer is TX and RX,
         * as HAL_SPI_Receive does internally in full-duplex master mode. */
        memset(s->rx, 0xFF, s->len);
        return HAL_SPI_TransmitReceive(c->hspi, s->rx, s->rx, len, c->timeout_ms);
    }
    for (size_t done = 0; done < s->len;) {
        size_t chunk = s->len - done;
        if (chunk > sizeof dummy_ff) {
            chunk = sizeof dummy_ff;
        }
        HAL_StatusTypeDef hal = HAL_SPI_Transmit(c->hspi, (uint8_t *)dummy_ff, (uint16_t)chunk,
                                                 c->timeout_ms);
        if (hal != HAL_OK) {
            return hal;
        }
        done += chunk;
    }
    return HAL_OK;
}

static bus_status_t spi_transaction(void *ctx, const spi_seg_t *segs, size_t nseg)
{
    const bus_hal_spi_t *c = ctx;
    if (segs == NULL || nseg == 0U) {
        return BUS_ERR_PARAM;
    }
    for (size_t i = 0; i < nseg; i++) {
        if (segs[i].len > UINT16_MAX) {
            return BUS_ERR_PARAM;
        }
    }

    HAL_GPIO_WritePin(c->cs_port, c->cs_pin, GPIO_PIN_RESET);
    HAL_StatusTypeDef hal = HAL_OK;
    for (size_t i = 0; i < nseg && hal == HAL_OK; i++) {
        if (segs[i].len > 0U) {
            hal = spi_segment(c, &segs[i]);
        }
    }
    /* CS is released on every path, so a failed transfer cannot leave the
     * flash selected and swallow the next command. */
    HAL_GPIO_WritePin(c->cs_port, c->cs_pin, GPIO_PIN_SET);
    return bus_hal_status(hal);
}

void bus_hal_spi_bind(spi_dev_t *dev, bus_hal_spi_t *ctx)
{
    dev->transaction = spi_transaction;
    dev->ctx = ctx;
}

/* ------------------------------------------------------------------ GPIO */
static void gpio_write(void *ctx, int level)
{
    const bus_hal_gpio_t *c = ctx;
    HAL_GPIO_WritePin(c->port, c->pin, level != 0 ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static int gpio_read(void *ctx)
{
    const bus_hal_gpio_t *c = ctx;
    return HAL_GPIO_ReadPin(c->port, c->pin) == GPIO_PIN_SET ? 1 : 0;
}

void bus_hal_gpio_bind(gpio_line_t *line, bus_hal_gpio_t *ctx)
{
    line->write = gpio_write;
    line->read = gpio_read;
    line->ctx = ctx;
}

/* ----------------------------------------------------------------- clock */
static void clock_delay_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    HAL_Delay(ms);
}

static uint32_t clock_now_ms(void *ctx)
{
    (void)ctx;
    return HAL_GetTick();
}

void bus_hal_clock_bind(sys_clock_t *clk)
{
    clk->delay_ms = clock_delay_ms;
    clk->now_ms = clock_now_ms;
    clk->ctx = NULL;
}
