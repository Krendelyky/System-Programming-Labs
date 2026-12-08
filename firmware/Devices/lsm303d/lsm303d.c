#include "lsm303d.h"

#define REG_OUT_X_L_M 0x08U
#define REG_CTRL1     0x20U
#define REG_CTRL2     0x21U
#define REG_CTRL5     0x24U
#define REG_CTRL6     0x25U
#define REG_CTRL7     0x26U
#define REG_OUT_X_L_A 0x28U
#define AUTO_INC      0x80U

typedef struct {
    uint8_t reg, value;
} reg_value_t;

static const reg_value_t config[] = {
    { REG_CTRL2, 0x18U }, /* accelerometer +-8 g: the 3 g shock threshold must fit */
    { REG_CTRL1, 0x6FU }, /* 100 Hz, block data update, X Y Z enabled */
    { REG_CTRL5, 0x64U }, /* magnetometer high resolution, 6.25 Hz */
    { REG_CTRL6, 0x00U }, /* magnetometer +-2 gauss */
    { REG_CTRL7, 0x00U }, /* magnetometer continuous conversion */
};

bus_status_t lsm303d_read_id(lsm303d_t *dev, uint8_t *id)
{
    if (dev == NULL || dev->bus == NULL || id == NULL) {
        return BUS_ERR_PARAM;
    }
    return i2c_read_regs(dev->bus, dev->addr, LSM303D_REG_WHO_AM_I, id, 1);
}

bus_status_t lsm303d_init(lsm303d_t *dev, const i2c_bus_t *bus, uint8_t addr7)
{
    if (dev == NULL || bus == NULL) {
        return BUS_ERR_PARAM;
    }
    dev->bus = bus;
    dev->addr = addr7;
    dev->who_am_i = 0;

    bus_status_t st = lsm303d_read_id(dev, &dev->who_am_i);
    if (st != BUS_OK) {
        return st;
    }
    if (dev->who_am_i != LSM303D_WHO_AM_I) {
        return BUS_ERR_ID;
    }
    for (size_t i = 0; i < sizeof config / sizeof config[0]; i++) {
        st = i2c_write_reg(bus, addr7, config[i].reg, config[i].value);
        if (st != BUS_OK) {
            return st;
        }
    }
    return BUS_OK;
}

int32_t lsm303d_raw_to_mg(int16_t raw)
{
    return scale_round(raw, 244, 1000);
}

int32_t lsm303d_raw_to_mgauss(int16_t raw)
{
    return scale_round(raw, 80, 1000);
}

static bus_status_t read_axes(const lsm303d_t *dev, uint8_t reg,
                              int32_t (*convert)(int16_t), vec3_t *out)
{
    if (dev == NULL || dev->bus == NULL || out == NULL) {
        return BUS_ERR_PARAM;
    }
    uint8_t raw[6];
    bus_status_t st = i2c_read_regs(dev->bus, dev->addr, (uint8_t)(reg | AUTO_INC), raw,
                                    sizeof raw);
    if (st != BUS_OK) {
        return st;
    }
    out->x = convert(le16s(&raw[0]));
    out->y = convert(le16s(&raw[2]));
    out->z = convert(le16s(&raw[4]));
    return BUS_OK;
}

bus_status_t lsm303d_read_accel_mg(const lsm303d_t *dev, vec3_t *out)
{
    return read_axes(dev, REG_OUT_X_L_A, lsm303d_raw_to_mg, out);
}

bus_status_t lsm303d_read_mag_mgauss(const lsm303d_t *dev, vec3_t *out)
{
    return read_axes(dev, REG_OUT_X_L_M, lsm303d_raw_to_mgauss, out);
}
