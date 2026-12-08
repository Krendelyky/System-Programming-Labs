#include "ov7670.h"

bus_status_t ov7670_hard_reset(const gpio_line_t *reset, const gpio_line_t *pwdn,
                               const sys_clock_t *clk)
{
    if (reset == NULL || pwdn == NULL || clk == NULL) {
        return BUS_ERR_PARAM;
    }
    pwdn->write(pwdn->ctx, 0);   /* power on */
    reset->write(reset->ctx, 0); /* reset active */
    clk->delay_ms(clk->ctx, OV7670_RESET_LOW_MS);
    reset->write(reset->ctx, 1);
    clk->delay_ms(clk->ctx, OV7670_RESET_WAIT_MS);
    return BUS_OK;
}

bus_status_t ov7670_read_reg(const ov7670_t *dev, uint8_t reg, uint8_t *value)
{
    if (dev == NULL || dev->bus == NULL || value == NULL) {
        return BUS_ERR_PARAM;
    }
    /* SCCB has no repeated START, so a STOP separates the two phases. */
    bus_status_t st = dev->bus->write(dev->bus->ctx, dev->addr, &reg, 1);
    if (st != BUS_OK) {
        return st;
    }
    return dev->bus->read(dev->bus->ctx, dev->addr, value, 1);
}

bus_status_t ov7670_write_reg(const ov7670_t *dev, uint8_t reg, uint8_t value)
{
    if (dev == NULL || dev->bus == NULL) {
        return BUS_ERR_PARAM;
    }
    return i2c_write_reg(dev->bus, dev->addr, reg, value);
}

bus_status_t ov7670_read_exposure(const ov7670_t *dev, ov7670_exposure_t *e)
{
    if (e == NULL) {
        return BUS_ERR_PARAM;
    }
    static const uint8_t regs[] = { OV7670_REG_AECHH, OV7670_REG_AECH, OV7670_REG_COM1,
                                    OV7670_REG_VREF, OV7670_REG_GAIN };
    uint8_t v[sizeof regs];
    for (size_t i = 0; i < sizeof regs; i++) {
        bus_status_t st = ov7670_read_reg(dev, regs[i], &v[i]);
        if (st != BUS_OK) {
            return st;
        }
    }
    e->exposure = (uint16_t)(((v[0] & 0x3FU) << 10) | (v[1] << 2) | (v[2] & 0x03U));
    e->gain = (uint16_t)(((v[3] & 0xC0U) << 2) | v[4]);
    return BUS_OK;
}

uint32_t ov7670_gain_x16(uint16_t gain)
{
    uint32_t g = 16U + (gain & 0x0FU);
    for (unsigned bit = 4; bit < 10; bit++) {
        if ((gain & (1U << bit)) != 0U) {
            g *= 2U;
        }
    }
    return g;
}

bus_status_t ov7670_read_id(ov7670_t *dev, uint8_t *pid, uint8_t *ver)
{
    if (pid == NULL || ver == NULL) {
        return BUS_ERR_PARAM;
    }
    bus_status_t st = ov7670_read_reg(dev, OV7670_REG_PID, pid);
    if (st != BUS_OK) {
        return st;
    }
    return ov7670_read_reg(dev, OV7670_REG_VER, ver);
}

bus_status_t ov7670_init(ov7670_t *dev, const i2c_bus_t *bus, uint8_t addr7)
{
    if (dev == NULL || bus == NULL) {
        return BUS_ERR_PARAM;
    }
    dev->bus = bus;
    dev->addr = addr7;
    dev->pid = 0;
    dev->ver = 0;

    bus_status_t st = ov7670_read_id(dev, &dev->pid, &dev->ver);
    if (st != BUS_OK) {
        return st;
    }
    return (dev->pid == OV7670_PID && dev->ver == OV7670_VER) ? BUS_OK : BUS_ERR_ID;
}
