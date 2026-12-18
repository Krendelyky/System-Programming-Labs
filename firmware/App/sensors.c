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

static void report(sensors_t *s, event_type_t type, uint8_t addr)
{
    if (s->events != NULL) {
        (void)events_push(s->events, type, board_micros(), addr);
    }
}

/* Outcome of a read: gives the device up after several failures in a row. */
static bool check(sensors_t *s, bus_status_t st, bool *ok, uint8_t *failures, uint8_t addr)
{
    if (count_error(s, st)) {
        *failures = 0;
        return true;
    }
    if (++*failures >= SENSORS_FAILURES_TO_LOSE) {
        *ok = false;
        *failures = 0;
        report(s, EVENT_SENSOR_LOST, addr);
    }
    return false;
}

static bool init_acc(sensors_t *s)
{
    return count_error(s, lsm303d_init(&s->acc, s->bus, BOARD_ADDR_LSM303D));
}

static bool init_gyro(sensors_t *s)
{
    return count_error(s, l3gd20_init(&s->gyro, s->bus, BOARD_ADDR_L3GD20));
}

void sensors_init(sensors_t *s, const i2c_bus_t *bus, const sys_clock_t *clk)
{
    memset(s, 0, sizeof *s);
    s->bus = bus;
    s->clk = clk;
    s->acc_ok = init_acc(s);
    s->gyro_ok = init_gyro(s);
}

/* Stores a sample only if the whole read succeeded. */
static void store_vec(const vec3_t *v, vec3_t *dst, uint32_t *counter)
{
    *dst = *v;
    (*counter)++;
}

bool sensors_read_accel(sensors_t *s)
{
    if (!s->acc_ok) {
        return false;
    }
    vec3_t v;
    bool fresh = false;
    /* Only a sample converted since the last read: a stale one after a reset
     * gave a false shock at boot, a repeated one would count twice. */
    const bus_status_t st = lsm303d_read_new_accel_mg(&s->acc, &v, &fresh);
    if (!check(s, st, &s->acc_ok, &s->acc_failures, BOARD_ADDR_LSM303D) || !fresh) {
        return false;
    }
    store_vec(&v, &s->accel_mg, &s->accel_count);
    return true;
}

bool sensors_read_mag(sensors_t *s)
{
    if (!s->acc_ok) {
        return false;
    }
    vec3_t v;
    const bus_status_t st = lsm303d_read_mag_mgauss(&s->acc, &v);
    if (!check(s, st, &s->acc_ok, &s->acc_failures, BOARD_ADDR_LSM303D)) {
        return false;
    }
    store_vec(&v, &s->mag_mgauss, &s->mag_count);
    return true;
}

bool sensors_read_gyro(sensors_t *s)
{
    if (!s->gyro_ok) {
        return false;
    }
    vec3_t v;
    const bus_status_t st = l3gd20_read_mdps(&s->gyro, &v);
    if (!check(s, st, &s->gyro_ok, &s->gyro_failures, BOARD_ADDR_L3GD20)) {
        return false;
    }
    store_vec(&v, &s->rate_mdps, &s->rate_count);
    return true;
}
