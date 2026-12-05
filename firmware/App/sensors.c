#include "sensors.h"

#include <string.h>

#include "board.h"

static bool count_error(sensors_t *s, bus_status_t st)
{
    if (st != BUS_OK) {
        s->errors++;
        return false;
    }
    return true;
}

void sensors_init(sensors_t *s, const i2c_bus_t *bus, const sys_clock_t *clk)
{
    memset(s, 0, sizeof *s);
    s->acc_ok = count_error(s, lsm303d_init(&s->acc, bus, BOARD_ADDR_LSM303D));
    s->gyro_ok = count_error(s, l3gd20_init(&s->gyro, bus, BOARD_ADDR_L3GD20));
    s->baro_ok = count_error(s, bmp180_init(&s->baro, bus, BOARD_ADDR_BMP180, clk));
}

/* Stores a sample only if the whole read succeeded. */
static bool store_vec(sensors_t *s, bus_status_t st, const vec3_t *v, vec3_t *dst,
                      uint32_t *counter)
{
    if (!count_error(s, st)) {
        return false;
    }
    *dst = *v;
    (*counter)++;
    return true;
}

bool sensors_read_accel(sensors_t *s)
{
    if (!s->acc_ok) {
        return false;
    }
    vec3_t v;
    bus_status_t st = lsm303d_read_accel_mg(&s->acc, &v);
    return store_vec(s, st, &v, &s->accel_mg, &s->accel_count);
}

bool sensors_read_mag(sensors_t *s)
{
    if (!s->acc_ok) {
        return false;
    }
    vec3_t v;
    bus_status_t st = lsm303d_read_mag_mgauss(&s->acc, &v);
    return store_vec(s, st, &v, &s->mag_mgauss, &s->mag_count);
}

bool sensors_read_gyro(sensors_t *s)
{
    if (!s->gyro_ok) {
        return false;
    }
    vec3_t v;
    bus_status_t st = l3gd20_read_mdps(&s->gyro, &v);
    return store_vec(s, st, &v, &s->rate_mdps, &s->rate_count);
}

bool sensors_read_baro(sensors_t *s)
{
    if (!s->baro_ok) {
        return false;
    }
    bmp180_data_t data;
    if (!count_error(s, bmp180_measure(&s->baro, &data))) {
        return false;
    }
    s->air = data;
    s->air_count++;
    return true;
}
