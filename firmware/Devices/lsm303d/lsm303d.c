#include "lsm303d.h"

#define REG_OUT_X_L_M 0x08U
#define REG_WHO_AM_I  0x0FU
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
    { REG_CTRL2, 0x00U }, /* accelerometer +-2 g */
    { REG_CTRL1, 0x5FU }, /* 50 Hz, block data update, X Y Z enabled */
    { REG_CTRL5, 0x64U }, /* magnetometer high resolution, 6.25 Hz */
    { REG_CTRL6, 0x00U }, /* magnetometer +-2 gauss */
    { REG_CTRL7, 0x00U }, /* magnetometer continuous conversion */
};

dev_status_t lsm303d_init(lsm303d_t *dev, const i2c_bus_t *i2c, uint8_t addr)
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
    if (dev->who_am_i != LSM303D_WHO_AM_I) {
        return DEV_ERR_ID;
    }
    for (size_t i = 0; i < sizeof config / sizeof config[0]; i++) {
        const uint8_t frame[2] = { config[i].reg, config[i].value };
        st = i2c->write(i2c->ctx, addr, frame, sizeof frame);
        if (st != DEV_OK) {
            return st;
        }
    }
    return DEV_OK;
}

int32_t lsm303d_raw_to_mg(int16_t raw)
{
    return scale_round(raw, 61, 1000);
}

int32_t lsm303d_raw_to_mgauss(int16_t raw)
{
    return scale_round(raw, 80, 1000);
}

static dev_status_t read_axes(const lsm303d_t *dev, uint8_t reg,
                              int32_t (*convert)(int16_t), vec3_t *out)
{
    if (dev == NULL || out == NULL) {
        return DEV_ERR_ARG;
    }
    uint8_t raw[6];
    dev_status_t st = dev->i2c->read_reg(dev->i2c->ctx, dev->addr, (uint8_t)(reg | AUTO_INC),
                                         raw, sizeof raw);
    if (st != DEV_OK) {
        return st;
    }
    out->x = convert(le16s(&raw[0]));
    out->y = convert(le16s(&raw[2]));
    out->z = convert(le16s(&raw[4]));
    return DEV_OK;
}

dev_status_t lsm303d_read_accel_mg(const lsm303d_t *dev, vec3_t *out)
{
    return read_axes(dev, REG_OUT_X_L_A, lsm303d_raw_to_mg, out);
}

dev_status_t lsm303d_read_mag_mgauss(const lsm303d_t *dev, vec3_t *out)
{
    return read_axes(dev, REG_OUT_X_L_M, lsm303d_raw_to_mgauss, out);
}
