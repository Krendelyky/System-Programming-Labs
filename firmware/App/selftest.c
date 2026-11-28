#include "selftest.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>

#include "bmp180.h"
#include "l3gd20h.h"
#include "lsm303d.h"
#include "ov7670.h"
#include "w25qxx.h"

/* Operating range of the BMP180. */
#define TEMP_MIN_DC (-400)
#define TEMP_MAX_DC 850
#define PRESS_MIN_PA 30000
#define PRESS_MAX_PA 110000

/* At rest the acceleration vector is 1 g within 10 %. */
#define ACCEL_MIN_MG 900
#define ACCEL_MAX_MG 1100

/* First conversion after enabling the sensors (50 Hz and 6.25 Hz). */
#define SENSOR_STARTUP_MS 200U

__attribute__((format(printf, 2, 3)))
static void report(const selftest_env_t *env, const char *fmt, ...)
{
    char line[128];
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(line, sizeof line, fmt, args);
    va_end(args);
    env->print(env->print_ctx, line);
}

static bool accel_plausible(const vec3_t *a)
{
    /* Compare squares to avoid a square root. Inputs are within +-2 g. */
    int32_t sq = a->x * a->x + a->y * a->y + a->z * a->z;
    return sq >= ACCEL_MIN_MG * ACCEL_MIN_MG && sq <= ACCEL_MAX_MG * ACCEL_MAX_MG;
}

static bool check_bmp180(const selftest_env_t *env)
{
    bmp180_t dev = { 0 };
    bmp180_data_t data = { 0 };
    dev_status_t st = bmp180_init(&dev, env->i2c, env->delay, BMP180_OSS_SINGLE);
    if (st == DEV_OK) {
        st = bmp180_measure(&dev, &data);
    }
    if (st == DEV_OK &&
        (data.temperature_dc < TEMP_MIN_DC || data.temperature_dc > TEMP_MAX_DC ||
         data.pressure_pa < PRESS_MIN_PA || data.pressure_pa > PRESS_MAX_PA)) {
        st = DEV_ERR_DATA;
    }
    report(env, "SELFTEST;dev=bmp180;status=%s;id=0x%02X;temp_dC=%ld;press_Pa=%ld",
           dev_status_str(st), dev.chip_id, (long)data.temperature_dc,
           (long)data.pressure_pa);
    return st == DEV_OK;
}

static bool check_lsm303d(const selftest_env_t *env)
{
    lsm303d_t dev = { 0 };
    vec3_t a = { 0 };
    vec3_t m = { 0 };
    dev_status_t st = lsm303d_init(&dev, env->i2c, LSM303D_I2C_ADDR);
    if (st == DEV_OK) {
        env->delay->delay_ms(env->delay->ctx, SENSOR_STARTUP_MS);
        st = lsm303d_read_accel_mg(&dev, &a);
    }
    if (st == DEV_OK) {
        st = lsm303d_read_mag_mgauss(&dev, &m);
    }
    if (st == DEV_OK && !accel_plausible(&a)) {
        st = DEV_ERR_DATA;
    }
    report(env,
           "SELFTEST;dev=lsm303d;status=%s;id=0x%02X;acc_mg=%ld,%ld,%ld;mag_mG=%ld,%ld,%ld",
           dev_status_str(st), dev.who_am_i, (long)a.x, (long)a.y, (long)a.z, (long)m.x,
           (long)m.y, (long)m.z);
    return st == DEV_OK;
}

static bool check_l3gd20h(const selftest_env_t *env)
{
    l3gd20h_t dev = { 0 };
    vec3_t w = { 0 };
    dev_status_t st = l3gd20h_init(&dev, env->i2c, L3GD20H_I2C_ADDR);
    if (st == DEV_OK) {
        env->delay->delay_ms(env->delay->ctx, SENSOR_STARTUP_MS);
        st = l3gd20h_read_mdps(&dev, &w);
    }
    report(env, "SELFTEST;dev=l3gd20h;status=%s;id=0x%02X;rate_mdps=%ld,%ld,%ld",
           dev_status_str(st), dev.who_am_i, (long)w.x, (long)w.y, (long)w.z);
    return st == DEV_OK;
}

static bool check_w25q32(const selftest_env_t *env)
{
    /* Identification only: erasing on every boot would wear the flash. */
    w25qxx_t dev = { 0 };
    dev_status_t st = w25qxx_init(&dev, env->flash_spi, env->delay);
    report(env, "SELFTEST;dev=w25q32;status=%s;jedec=%02X%02X%02X", dev_status_str(st),
           dev.id.manufacturer, dev.id.memory_type, dev.id.capacity);
    return st == DEV_OK;
}

static bool check_ov7670(const selftest_env_t *env)
{
    ov7670_t dev = { 0 };
    dev_status_t st = ov7670_init(&dev, env->i2c);
    report(env, "SELFTEST;dev=ov7670;status=%s;pid=0x%02X;ver=0x%02X", dev_status_str(st),
           dev.pid, dev.ver);
    return st == DEV_OK;
}

unsigned selftest_run(const selftest_env_t *env)
{
    static bool (*const checks[])(const selftest_env_t *) = {
        check_bmp180, check_lsm303d, check_l3gd20h, check_w25q32, check_ov7670,
    };
    const unsigned total = sizeof checks / sizeof checks[0];

    unsigned failed = 0;
    for (unsigned i = 0; i < total; i++) {
        if (!checks[i](env)) {
            failed++;
        }
    }
    report(env, "SELFTEST;summary;passed=%u;failed=%u", total - failed, failed);
    return failed;
}
