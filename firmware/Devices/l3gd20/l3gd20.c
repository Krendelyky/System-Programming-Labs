#include "l3gd20.h"

#define REG_CTRL1   0x20U
#define REG_CTRL4   0x23U
#define REG_OUT_X_L 0x28U
#define AUTO_INC    0x80U

#define CTRL1_ENABLE  0x0FU /* normal mode, X Y Z enabled */
#define CTRL4_BDU_500 0x90U /* block data update, +-500 dps: above the 300 dps threshold */

bus_status_t l3gd20_read_id(l3gd20_t *dev, uint8_t *id)
{
    if (dev == NULL || dev->bus == NULL || id == NULL) {
        return BUS_ERR_PARAM;
    }
    return i2c_read_regs(dev->bus, dev->addr, L3GD20_REG_WHO_AM_I, id, 1);
}

bus_status_t l3gd20_init(l3gd20_t *dev, const i2c_bus_t *bus, uint8_t addr7)
{
    if (dev == NULL || bus == NULL) {
        return BUS_ERR_PARAM;
    }
    dev->bus = bus;
    dev->addr = addr7;
    dev->who_am_i = 0;

    bus_status_t st = l3gd20_read_id(dev, &dev->who_am_i);
    if (st != BUS_OK) {
        return st;
    }
    if (dev->who_am_i != L3GD20_WHO_AM_I) {
        return BUS_ERR_ID;
    }
    st = i2c_write_reg(bus, addr7, REG_CTRL4, CTRL4_BDU_500);
    if (st != BUS_OK) {
        return st;
    }
    return i2c_write_reg(bus, addr7, REG_CTRL1, CTRL1_ENABLE);
}

int32_t l3gd20_raw_to_mdps(int16_t raw)
{
    return scale_round(raw, 35, 2);
}

bus_status_t l3gd20_read_mdps(const l3gd20_t *dev, vec3_t *out)
{
    if (dev == NULL || dev->bus == NULL || out == NULL) {
        return BUS_ERR_PARAM;
    }
    uint8_t raw[6];
    bus_status_t st = i2c_read_regs(dev->bus, dev->addr, REG_OUT_X_L | AUTO_INC, raw,
                                    sizeof raw);
    if (st != BUS_OK) {
        return st;
    }
    out->x = l3gd20_raw_to_mdps(le16s(&raw[0]));
    out->y = l3gd20_raw_to_mdps(le16s(&raw[2]));
    out->z = l3gd20_raw_to_mdps(le16s(&raw[4]));
    return BUS_OK;
}
