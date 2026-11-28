#include "bmp180.h"

#define REG_CALIB     0xAAU
#define REG_ID        0xD0U
#define REG_CTRL_MEAS 0xF4U
#define REG_OUT_MSB   0xF6U

#define CMD_TEMPERATURE 0x2EU
#define CMD_PRESSURE    0x34U

#define CALIB_WORDS 11U

/* Maximum conversion times rounded up to whole milliseconds. */
#define TEMPERATURE_DELAY_MS 5U
static const uint32_t pressure_delay_ms[] = { 5U, 8U, 14U, 26U };

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static dev_status_t read_calib(bmp180_t *dev)
{
    uint8_t raw[CALIB_WORDS * 2U];
    dev_status_t st = dev->i2c->read_reg(dev->i2c->ctx, BMP180_I2C_ADDR, REG_CALIB, raw,
                                         sizeof raw);
    if (st != DEV_OK) {
        return st;
    }

    uint16_t w[CALIB_WORDS];
    for (size_t i = 0; i < CALIB_WORDS; i++) {
        w[i] = be16(&raw[2U * i]);
        /* Datasheet 3.4: 0x0000 and 0xFFFF indicate a failed EEPROM read. */
        if (w[i] == 0x0000U || w[i] == 0xFFFFU) {
            return DEV_ERR_DATA;
        }
    }

    bmp180_calib_t *c = &dev->calib;
    c->ac1 = (int16_t)w[0];
    c->ac2 = (int16_t)w[1];
    c->ac3 = (int16_t)w[2];
    c->ac4 = w[3];
    c->ac5 = w[4];
    c->ac6 = w[5];
    c->b1 = (int16_t)w[6];
    c->b2 = (int16_t)w[7];
    c->mb = (int16_t)w[8];
    c->mc = (int16_t)w[9];
    c->md = (int16_t)w[10];
    return DEV_OK;
}

dev_status_t bmp180_init(bmp180_t *dev, const i2c_bus_t *i2c, const delay_if_t *delay,
                         bmp180_oss_t oss)
{
    if (dev == NULL || i2c == NULL || delay == NULL || (unsigned)oss > BMP180_OSS_8) {
        return DEV_ERR_ARG;
    }
    dev->i2c = i2c;
    dev->delay = delay;
    dev->oss = oss;
    dev->chip_id = 0;

    dev_status_t st = i2c->read_reg(i2c->ctx, BMP180_I2C_ADDR, REG_ID, &dev->chip_id, 1);
    if (st != DEV_OK) {
        return st;
    }
    if (dev->chip_id != BMP180_CHIP_ID) {
        return DEV_ERR_ID;
    }
    return read_calib(dev);
}

static dev_status_t convert(bmp180_t *dev, uint8_t command, uint32_t wait_ms, uint8_t *out,
                            size_t len)
{
    const uint8_t frame[2] = { REG_CTRL_MEAS, command };
    dev_status_t st = dev->i2c->write(dev->i2c->ctx, BMP180_I2C_ADDR, frame, sizeof frame);
    if (st != DEV_OK) {
        return st;
    }
    dev->delay->delay_ms(dev->delay->ctx, wait_ms);
    return dev->i2c->read_reg(dev->i2c->ctx, BMP180_I2C_ADDR, REG_OUT_MSB, out, len);
}

dev_status_t bmp180_measure(bmp180_t *dev, bmp180_data_t *out)
{
    if (dev == NULL || out == NULL) {
        return DEV_ERR_ARG;
    }

    uint8_t raw[3];
    dev_status_t st = convert(dev, CMD_TEMPERATURE, TEMPERATURE_DELAY_MS, raw, 2);
    if (st != DEV_OK) {
        return st;
    }
    int32_t ut = be16(raw);

    uint8_t command = (uint8_t)(CMD_PRESSURE | ((unsigned)dev->oss << 6));
    st = convert(dev, command, pressure_delay_ms[dev->oss], raw, 3);
    if (st != DEV_OK) {
        return st;
    }
    uint32_t word = ((uint32_t)raw[0] << 16) | ((uint32_t)raw[1] << 8) | raw[2];
    int32_t up = (int32_t)(word >> (8U - (unsigned)dev->oss));

    return bmp180_compensate(&dev->calib, dev->oss, ut, up, out);
}

/*
 * Datasheet section 3.5, figure 4. Divisions by powers of two are arithmetic
 * shifts, as in the Bosch reference driver; GCC defines >> on negative values
 * that way. Multiplications use "*" because shifting a negative value left is
 * undefined.
 */
dev_status_t bmp180_compensate(const bmp180_calib_t *calib, bmp180_oss_t oss, int32_t ut,
                               int32_t up, bmp180_data_t *out)
{
    if (calib == NULL || out == NULL || (unsigned)oss > BMP180_OSS_8) {
        return DEV_ERR_ARG;
    }

    int32_t x1 = ((ut - (int32_t)calib->ac6) * (int32_t)calib->ac5) >> 15;
    if (x1 + calib->md == 0) {
        return DEV_ERR_DATA;
    }
    int32_t x2 = ((int32_t)calib->mc * 2048) / (x1 + calib->md);
    int32_t b5 = x1 + x2;
    int32_t temperature = (b5 + 8) >> 4;

    int32_t b6 = b5 - 4000;
    x1 = (calib->b2 * ((b6 * b6) >> 12)) >> 11;
    x2 = (calib->ac2 * b6) >> 11;
    int32_t x3 = x1 + x2;
    int32_t b3 = (((calib->ac1 * 4 + x3) * (1 << (unsigned)oss)) + 2) / 4;
    x1 = (calib->ac3 * b6) >> 13;
    x2 = (calib->b1 * ((b6 * b6) >> 12)) >> 16;
    x3 = (x1 + x2 + 2) >> 2;
    uint32_t b4 = ((uint32_t)calib->ac4 * (uint32_t)(x3 + 32768)) >> 15;
    if (b4 == 0U) {
        return DEV_ERR_DATA;
    }
    uint32_t b7 = ((uint32_t)up - (uint32_t)b3) * (50000U >> (unsigned)oss);
    int32_t p = (b7 < 0x80000000U) ? (int32_t)((b7 * 2U) / b4) : (int32_t)((b7 / b4) * 2U);
    x1 = (p >> 8) * (p >> 8);
    x1 = (x1 * 3038) >> 16;
    x2 = (-7357 * p) >> 16;
    p += (x1 + x2 + 3791) >> 4;

    out->temperature_dc = temperature;
    out->pressure_pa = p;
    return DEV_OK;
}
