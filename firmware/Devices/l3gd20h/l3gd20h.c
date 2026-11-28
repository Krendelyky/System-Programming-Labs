#include "l3gd20h.h"

#define REG_WHO_AM_I 0x0FU
#define REG_CTRL1    0x20U
#define REG_CTRL4    0x23U
#define REG_OUT_X_L  0x28U
#define AUTO_INC     0x80U

#define CTRL1_ENABLE   0x0FU /* normal mode, X Y Z enabled */
#define CTRL4_BDU_245  0x80U /* block data update, +-245 dps */

static dev_status_t write_reg(const l3gd20h_t *dev, uint8_t reg, uint8_t value)
{
    const uint8_t frame[2] = { reg, value };
    return dev->i2c->write(dev->i2c->ctx, dev->addr, frame, sizeof frame);
}

dev_status_t l3gd20h_init(l3gd20h_t *dev, const i2c_bus_t *i2c, uint8_t addr)
{
    if (dev == NULL || i2c == NULL) {
        return DEV_ERR_ARG;
    }
    dev->i2c = i2c;
    dev->addr = addr;
    dev->who_am_i = 0;

    dev_status_t st = i2c->read_reg(i2c->ctx, addr, REG_WHO_AM_I, &dev->who_am_i, 1);
    if (st != DEV_OK) {
        return st;
    }
    if (dev->who_am_i != L3GD20H_WHO_AM_I && dev->who_am_i != L3GD20_WHO_AM_I) {
        return DEV_ERR_ID;
    }
    st = write_reg(dev, REG_CTRL4, CTRL4_BDU_245);
    if (st != DEV_OK) {
        return st;
    }
    return write_reg(dev, REG_CTRL1, CTRL1_ENABLE);
}

int32_t l3gd20h_raw_to_mdps(int16_t raw)
{
    return scale_round(raw, 875, 100);
}

dev_status_t l3gd20h_read_mdps(const l3gd20h_t *dev, vec3_t *out)
{
    if (dev == NULL || out == NULL) {
        return DEV_ERR_ARG;
    }
    uint8_t raw[6];
    dev_status_t st = dev->i2c->read_reg(dev->i2c->ctx, dev->addr, REG_OUT_X_L | AUTO_INC,
                                         raw, sizeof raw);
    if (st != DEV_OK) {
        return st;
    }
    out->x = l3gd20h_raw_to_mdps(le16s(&raw[0]));
    out->y = l3gd20h_raw_to_mdps(le16s(&raw[2]));
    out->z = l3gd20h_raw_to_mdps(le16s(&raw[4]));
    return DEV_OK;
}
