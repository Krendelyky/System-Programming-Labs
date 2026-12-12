#include "bmp180.h"

#include "vec3.h"

#define REG_CALIB     0xAAU
#define REG_ID        BMP180_REG_ID
#define REG_CTRL_MEAS 0xF4U
#define REG_OUT_MSB   0xF6U

#define CMD_TEMPERATURE 0x2EU
#define CMD_PRESSURE    0x34U

#define CALIB_WORDS 11U

/* Maximum conversion times rounded up to whole milliseconds. */
#define TEMPERATURE_DELAY_MS 5U
static const uint32_t pressure_delay_ms[] = { 5U, 8U, 14U, 26U };

static bus_status_t read_calib(bmp180_t *dev)
{
    uint8_t raw[CALIB_WORDS * 2U];
    bus_status_t st = i2c_read_regs(dev->bus, dev->addr, REG_CALIB, raw,
                                         sizeof raw);
    if (st != BUS_OK) {
        return st;
    }

    uint16_t w[CALIB_WORDS];
    for (size_t i = 0; i < CALIB_WORDS; i++) {
        w[i] = be16(&raw[2U * i]);
        /* Datasheet 3.4: 0x0000 and 0xFFFF indicate a failed EEPROM read. */
        if (w[i] == 0x0000U || w[i] == 0xFFFFU) {
            return BUS_ERR_DATA;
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
    return BUS_OK;
}

bus_status_t bmp180_read_id(bmp180_t *dev, uint8_t *id)
{
    if (dev == NULL || dev->bus == NULL || id == NULL) {
        return BUS_ERR_PARAM;
    }
    return i2c_read_regs(dev->bus, dev->addr, REG_ID, id, 1);
}

bus_status_t bmp180_init(bmp180_t *dev, const i2c_bus_t *bus, uint8_t addr7,
                         const sys_clock_t *clk)
{
    if (dev == NULL || bus == NULL || clk == NULL) {
        return BUS_ERR_PARAM;
    }
    dev->bus = bus;
    dev->addr = addr7;
    dev->clk = clk;
    dev->oss = BMP180_OSS_SINGLE;
    dev->chip_id = 0;
    dev->phase = BMP180_IDLE;

    bus_status_t st = bmp180_read_id(dev, &dev->chip_id);
    if (st != BUS_OK) {
        return st;
    }
    if (dev->chip_id != BMP180_CHIP_ID) {
        return BUS_ERR_ID;
    }
    return read_calib(dev);
}

static bus_status_t start_conversion(const bmp180_t *dev, uint8_t command)
{
    const uint8_t frame[2] = { REG_CTRL_MEAS, command };
    return dev->bus->write(dev->bus->ctx, dev->addr, frame, sizeof frame);
}

static uint8_t pressure_command(const bmp180_t *dev)
{
    return (uint8_t)(CMD_PRESSURE | ((unsigned)dev->oss << 6));
}

static bus_status_t read_temperature(const bmp180_t *dev, int32_t *ut)
{
    uint8_t raw[2] = { 0 };
    bus_status_t st = i2c_read_regs(dev->bus, dev->addr, REG_OUT_MSB, raw, sizeof raw);
    if (st == BUS_OK) {
        *ut = be16(raw);
    }
    return st;
}

static bus_status_t read_pressure(const bmp180_t *dev, int32_t ut, bmp180_data_t *out)
{
    uint8_t raw[3] = { 0 };
    bus_status_t st = i2c_read_regs(dev->bus, dev->addr, REG_OUT_MSB, raw, sizeof raw);
    if (st != BUS_OK) {
        return st;
    }
    uint32_t word = ((uint32_t)raw[0] << 16) | ((uint32_t)raw[1] << 8) | raw[2];
    int32_t up = (int32_t)(word >> (8U - (unsigned)dev->oss));
    return bmp180_compensate(&dev->calib, dev->oss, ut, up, out);
}

static bool valid(const bmp180_t *dev)
{
    return dev != NULL && (unsigned)dev->oss <= BMP180_OSS_8;
}

bus_status_t bmp180_measure(bmp180_t *dev, bmp180_data_t *out)
{
    if (!valid(dev) || out == NULL) {
        return BUS_ERR_PARAM;
    }
    dev->phase = BMP180_IDLE; /* a blocking measurement replaces a running one */

    bus_status_t st = start_conversion(dev, CMD_TEMPERATURE);
    if (st != BUS_OK) {
        return st;
    }
    dev->clk->delay_ms(dev->clk->ctx, TEMPERATURE_DELAY_MS);
    int32_t ut = 0;
    st = read_temperature(dev, &ut);
    if (st == BUS_OK) {
        st = start_conversion(dev, pressure_command(dev));
    }
    if (st != BUS_OK) {
        return st;
    }
    dev->clk->delay_ms(dev->clk->ctx, pressure_delay_ms[dev->oss]);
    return read_pressure(dev, ut, out);
}

bus_status_t bmp180_start(bmp180_t *dev)
{
    if (!valid(dev)) {
        return BUS_ERR_PARAM;
    }
    bus_status_t st = start_conversion(dev, CMD_TEMPERATURE);
    dev->phase = st == BUS_OK ? BMP180_TEMPERATURE : BMP180_IDLE;
    dev->started_ms = dev->clk->now_ms(dev->clk->ctx);
    return st;
}

uint32_t bmp180_remaining_ms(const bmp180_t *dev)
{
    if (!valid(dev) || dev->phase == BMP180_IDLE) {
        return 0U;
    }
    const uint32_t wait = dev->phase == BMP180_TEMPERATURE ? TEMPERATURE_DELAY_MS
                                                           : pressure_delay_ms[dev->oss];
    const uint32_t elapsed = dev->clk->now_ms(dev->clk->ctx) - dev->started_ms;
    /* bmp180_poll() wants strictly more than wait. */
    return elapsed > wait ? 0U : wait - elapsed + 1U;
}

bus_status_t bmp180_poll(bmp180_t *dev, bmp180_data_t *out, bool *done)
{
    if (!valid(dev) || out == NULL || done == NULL || dev->phase == BMP180_IDLE) {
        return BUS_ERR_PARAM;
    }
    *done = false;

    const uint32_t wait = dev->phase == BMP180_TEMPERATURE ? TEMPERATURE_DELAY_MS
                                                           : pressure_delay_ms[dev->oss];
    const uint32_t now = dev->clk->now_ms(dev->clk->ctx);
    /* Strictly longer: a millisecond tick may be almost over when we start. */
    if (now - dev->started_ms <= wait) {
        return BUS_OK;
    }

    if (dev->phase == BMP180_TEMPERATURE) {
        bus_status_t st = read_temperature(dev, &dev->ut);
        if (st == BUS_OK) {
            st = start_conversion(dev, pressure_command(dev));
        }
        dev->phase = st == BUS_OK ? BMP180_PRESSURE : BMP180_IDLE;
        dev->started_ms = now;
        return st;
    }

    dev->phase = BMP180_IDLE;
    bus_status_t st = read_pressure(dev, dev->ut, out);
    *done = st == BUS_OK;
    return st;
}

/*
 * Datasheet section 3.5, figure 4. Divisions by powers of two are arithmetic
 * shifts, as in the Bosch reference driver; GCC defines >> on negative values
 * that way. Multiplications use "*" because shifting a negative value left is
 * undefined.
 *
 * Intermediates are 64-bit: with the datasheet's int32 arithmetic a corrupt
 * calibration or raw word from the bus overflows (undefined behaviour, found
 * by UBSan in the host tests). For every valid input the results are the same.
 */
bus_status_t bmp180_compensate(const bmp180_calib_t *calib, bmp180_oss_t oss, int32_t ut,
                               int32_t up, bmp180_data_t *out)
{
    if (calib == NULL || out == NULL || (unsigned)oss > BMP180_OSS_8) {
        return BUS_ERR_PARAM;
    }

    int64_t x1 = (((int64_t)ut - calib->ac6) * calib->ac5) >> 15;
    if (x1 + calib->md == 0) {
        return BUS_ERR_DATA;
    }
    int64_t x2 = ((int64_t)calib->mc * 2048) / (x1 + calib->md);
    int64_t b5 = x1 + x2;
    int64_t temperature = (b5 + 8) >> 4;

    int64_t b6 = b5 - 4000;
    x1 = (calib->b2 * ((b6 * b6) >> 12)) >> 11;
    x2 = (calib->ac2 * b6) >> 11;
    int64_t x3 = x1 + x2;
    int64_t b3 = ((((int64_t)calib->ac1 * 4 + x3) * (1 << (unsigned)oss)) + 2) / 4;
    x1 = (calib->ac3 * b6) >> 13;
    x2 = (calib->b1 * ((b6 * b6) >> 12)) >> 16;
    x3 = (x1 + x2 + 2) >> 2;
    int64_t b4 = ((int64_t)calib->ac4 * (x3 + 32768)) >> 15;
    int64_t b7 = ((int64_t)up - b3) * (int64_t)(50000U >> (unsigned)oss);
    /* Negative b4 or b7 would be uint32 wrap-around in the reference code:
     * the inputs cannot come from a working sensor. */
    if (b4 <= 0 || b7 < 0) {
        return BUS_ERR_DATA;
    }
    int64_t p = (b7 * 2) / b4;
    if (p > INT32_MAX) {
        return BUS_ERR_DATA;
    }
    x1 = (p >> 8) * (p >> 8);
    x1 = (x1 * 3038) >> 16;
    x2 = (-7357 * p) >> 16;
    p += (x1 + x2 + 3791) >> 4;
    if (p < 0 || p > INT32_MAX || temperature < INT32_MIN || temperature > INT32_MAX) {
        return BUS_ERR_DATA;
    }

    out->temperature_dc = (int32_t)temperature;
    out->pressure_pa = (int32_t)p;
    return BUS_OK;
}
