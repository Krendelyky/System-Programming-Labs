#include "sensors.h"

#include <stdatomic.h>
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

static bool init_baro(sensors_t *s)
{
    if (!count_error(s, bmp180_init(&s->baro, s->bus, BOARD_ADDR_BMP180, s->clk))) {
        return false;
    }
    /* Eight samples per measurement: about 0.25 m of noise for the 5 m of FR-04.
     * The longer conversion costs nothing, it is not waited for. */
    s->baro.oss = BMP180_OSS_8;
    return true;
}

void sensors_init(sensors_t *s, const i2c_bus_t *bus, const sys_clock_t *clk)
{
    memset(s, 0, sizeof *s);
    s->bus = bus;
    s->clk = clk;
    s->acc_ok = init_acc(s);
    s->gyro_ok = init_gyro(s);
    s->baro_ok = init_baro(s);
}

static void probe(sensors_t *s, bool *ok, bool (*init)(sensors_t *), uint8_t addr)
{
    if (!*ok && init(s)) {
        *ok = true;
        report(s, EVENT_SENSOR_BACK, addr);
    }
}

bool sensors_recover(sensors_t *s)
{
    const bool imu_lost = !s->imu_owned && (!s->acc_ok || !s->gyro_ok);
    if (!imu_lost && s->baro_ok) {
        return false;
    }
    /* A slave may hold the bus, and the peripheral may be stuck in "busy". */
    (void)board_i2c_sensors_reset();
    if (!s->imu_owned) {
        probe(s, &s->acc_ok, init_acc, BOARD_ADDR_LSM303D);
        probe(s, &s->gyro_ok, init_gyro, BOARD_ADDR_L3GD20);
    }
    probe(s, &s->baro_ok, init_baro, BOARD_ADDR_BMP180);
    return true;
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

bool sensors_baro_busy(const sensors_t *s)
{
    return s->baro_ok && s->baro.phase != BMP180_IDLE;
}

uint32_t sensors_baro_wait_ms(const sensors_t *s)
{
    return sensors_baro_busy(s) ? bmp180_remaining_ms(&s->baro) : 0U;
}

void sensors_restart_baro(sensors_t *s)
{
    s->baro.phase = BMP180_IDLE;
}

static bool check_baro(sensors_t *s, bus_status_t st)
{
    return check(s, st, &s->baro_ok, &s->baro_failures, BOARD_ADDR_BMP180);
}

bool sensors_start_baro(sensors_t *s)
{
    if (!s->baro_ok) {
        return false;
    }
    const bus_status_t st = bmp180_start(&s->baro);
    /* The start alone proves little: only a complete measurement clears the
     * failure count. */
    return st == BUS_OK || check_baro(s, st);
}

bool sensors_poll_baro(sensors_t *s)
{
    if (!s->baro_ok || s->baro.phase == BMP180_IDLE) {
        return false;
    }
    const bmp180_phase_t before = s->baro.phase;
    bmp180_data_t data;
    bool done = false;
    const bus_status_t st = bmp180_poll(&s->baro, &data, &done);
    if (st != BUS_OK) {
        return check_baro(s, st);
    }
    if (done) {
        (void)check_baro(s, st);
        s->air = data;
        /* LR4: the detectors read air in a task of higher priority, which can
         * preempt us but not the other way round: the data first, then the count
         * that tells them it is new. */
        atomic_signal_fence(memory_order_release);
        s->air_count++;
    }
    return s->baro.phase != before;
}
