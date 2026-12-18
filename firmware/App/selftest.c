#include "selftest.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>

#include "board.h"
#include "bmp180.h"
#include "l3gd20.h"
#include "lsm303d.h"
#include "ov7670.h"
#include "w25q.h"

/* Operating range of the BMP180 (datasheet, table 1). */
#define TEMP_MIN_DC  (-400)
#define TEMP_MAX_DC  850
#define PRESS_MIN_PA 30000
#define PRESS_MAX_PA 110000

/* At rest the acceleration vector is 1 g within 10 %. */
#define ACCEL_MIN_MG 900
#define ACCEL_MAX_MG 1100

/* First conversion after enabling the sensors (50 Hz and 6.25 Hz ODR). */
#define SENSOR_STARTUP_MS 200U

/* Valid 7-bit addresses: 0x00-0x07 and 0x78-0x7F are reserved (UM10204, 3.1.12). */
#define SCAN_FIRST 0x08U
#define SCAN_LAST  0x77U

typedef struct {
    const selftest_env_t *env;
    unsigned pass, fail;
} run_t;

__attribute__((format(printf, 2, 3)))
static void print(const selftest_env_t *env, const char *fmt, ...)
{
    char line[128];
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(line, sizeof line, fmt, args);
    va_end(args);
    env->print(env->print_ctx, line);
}

/* One self-test line. details already starts with ',' or is empty. */
static void report(run_t *run, const char *device, bus_status_t st, const char *details)
{
    if (st == BUS_OK) {
        run->pass++;
        print(run->env, "SELFTEST,%s,OK%s", device, details);
    } else {
        run->fail++;
        print(run->env, "SELFTEST,%s,FAIL%s,err=%s", device, details, bus_status_str(st));
    }
}

static void report_skip(run_t *run, const char *device)
{
    print(run->env, "SELFTEST,%s,SKIP", device);
}

/* A successful read with the wrong value is an identification error.
 * Call it after the read, never as check_id(read(&id), id, ...): the order in
 * which C evaluates arguments is unspecified. */
static bus_status_t check_id(bus_status_t st, uint8_t got, uint8_t expected)
{
    return (st == BUS_OK && got != expected) ? BUS_ERR_ID : st;
}

static void report_id(run_t *run, const char *device, bus_status_t st, uint8_t got,
                      uint8_t expected)
{
    char details[32];
    (void)snprintf(details, sizeof details, ",id=0x%02X,exp=0x%02X", got, expected);
    report(run, device, check_id(st, got, expected), details);
}

/* Integer square root, enough for |a|^2 of a +-8 g sensor. */
static int32_t isqrt(int32_t v)
{
    int32_t r = 0;
    while ((r + 1) * (r + 1) <= v) {
        r++;
    }
    return r;
}

/* t in 0.1 degC -> "-1.5", "23.4" (no float formatting on newlib-nano). */
static void format_dc(char *buf, size_t size, int32_t dc)
{
    const char *sign = dc < 0 ? "-" : "";
    int32_t mag = dc < 0 ? -dc : dc;
    (void)snprintf(buf, size, "%s%ld.%ld", sign, (long)(mag / 10), (long)(mag % 10));
}

/* ------------------------------------------------------------ phase 2 */
static void check_lsm303d(run_t *run, bool identified)
{
    if (!identified) {
        report_skip(run, "lsm303d_acc");
        report_skip(run, "lsm303d_mag");
        return;
    }
    const selftest_env_t *env = run->env;
    lsm303d_t dev;
    vec3_t a = { 0 }, m = { 0 };
    bus_status_t st = lsm303d_init(&dev, env->i2c, BOARD_ADDR_LSM303D);
    if (st == BUS_OK) {
        env->clk->delay_ms(env->clk->ctx, SENSOR_STARTUP_MS);
        st = lsm303d_read_accel_mg(&dev, &a);
    }
    int32_t norm = isqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    bus_status_t acc_st = st;
    if (acc_st == BUS_OK && (norm < ACCEL_MIN_MG || norm > ACCEL_MAX_MG)) {
        acc_st = BUS_ERR_DATA;
    }
    char details[96];
    (void)snprintf(details, sizeof details, ",x_mg=%ld,y_mg=%ld,z_mg=%ld,acc_mg=%ld",
                   (long)a.x, (long)a.y, (long)a.z, (long)norm);
    report(run, "lsm303d_acc", acc_st, details);

    if (st == BUS_OK) {
        st = lsm303d_read_mag_mgauss(&dev, &m);
    }
    (void)snprintf(details, sizeof details, ",x_mgauss=%ld,y_mgauss=%ld,z_mgauss=%ld",
                   (long)m.x, (long)m.y, (long)m.z);
    report(run, "lsm303d_mag", st, details);
}

static void check_l3gd20(run_t *run, bool identified)
{
    if (!identified) {
        report_skip(run, "l3gd20_gyro");
        return;
    }
    const selftest_env_t *env = run->env;
    l3gd20_t dev;
    vec3_t w = { 0 };
    bus_status_t st = l3gd20_init(&dev, env->i2c, BOARD_ADDR_L3GD20);
    if (st == BUS_OK) {
        env->clk->delay_ms(env->clk->ctx, SENSOR_STARTUP_MS);
        st = l3gd20_read_mdps(&dev, &w);
    }
    char details[96];
    (void)snprintf(details, sizeof details, ",x_mdps=%ld,y_mdps=%ld,z_mdps=%ld", (long)w.x,
                   (long)w.y, (long)w.z);
    report(run, "l3gd20_gyro", st, details);
}

static void check_bmp180(run_t *run, bool identified)
{
    if (!identified) {
        report_skip(run, "bmp180_data");
        return;
    }
    const selftest_env_t *env = run->env;
    bmp180_t dev;
    bmp180_data_t data = { 0 };
    bus_status_t st = bmp180_init(&dev, env->i2c, BOARD_ADDR_BMP180, env->clk);
    if (st == BUS_OK) {
        st = bmp180_measure(&dev, &data);
    }
    if (st == BUS_OK &&
        (data.temperature_dc < TEMP_MIN_DC || data.temperature_dc > TEMP_MAX_DC ||
         data.pressure_pa < PRESS_MIN_PA || data.pressure_pa > PRESS_MAX_PA)) {
        st = BUS_ERR_DATA;
    }
    char t[16], details[64];
    format_dc(t, sizeof t, data.temperature_dc);
    (void)snprintf(details, sizeof details, ",t_c=%s,p_pa=%ld", t, (long)data.pressure_pa);
    report(run, "bmp180_data", st, details);
}

/* ------------------------------------------------------------- public */
unsigned selftest_scan_i2c(const selftest_env_t *env)
{
    print(env, "[INIT] Scanning I2C sensor bus...");
    unsigned found = 0;
    for (uint8_t addr = SCAN_FIRST; addr <= SCAN_LAST; addr++) {
        uint8_t byte;
        if (env->i2c->read(env->i2c->ctx, addr, &byte, 1) == BUS_OK) {
            print(env, "  -> Found I2C device at 0x%02X", addr);
            found++;
        }
    }
    if (found == 0U) {
        print(env, "  -> [WARN] No I2C ACK received (check wiring)");
    }
    return found;
}

/* Phase 1 for the groups in which; ok[] gets the result per GY-89 sensor. */
static void identify(run_t *run, unsigned which, bool ok[3])
{
    const selftest_env_t *env = run->env;
    lsm303d_t acc = { .bus = env->i2c, .addr = BOARD_ADDR_LSM303D };
    l3gd20_t gyro = { .bus = env->i2c, .addr = BOARD_ADDR_L3GD20 };
    bmp180_t baro = { .bus = env->i2c, .addr = BOARD_ADDR_BMP180 };
    ov7670_t cam = { .bus = env->i2c, .addr = BOARD_ADDR_OV7670 };
    w25q_t flash = { .spi = env->flash, .clk = env->clk };
    uint8_t id;
    bus_status_t st;

    if ((which & SELFTEST_ID_GY89) != 0U) {
        id = 0;
        st = lsm303d_read_id(&acc, &id);
        st = check_id(st, id, LSM303D_WHO_AM_I);
        report_id(run, "lsm303d", st, id, LSM303D_WHO_AM_I);
        ok[0] = st == BUS_OK;

        id = 0;
        st = l3gd20_read_id(&gyro, &id);
        st = check_id(st, id, L3GD20_WHO_AM_I);
        report_id(run, "l3gd20", st, id, L3GD20_WHO_AM_I);
        ok[1] = st == BUS_OK;

        id = 0;
        st = bmp180_read_id(&baro, &id);
        st = check_id(st, id, BMP180_CHIP_ID);
        report_id(run, "bmp180", st, id, BMP180_CHIP_ID);
        ok[2] = st == BUS_OK;
    }

    if ((which & SELFTEST_ID_CAMERA) != 0U) {
        /* PID and VER are separate SCCB reads, each reported on its own. */
        id = 0;
        st = ov7670_read_reg(&cam, OV7670_REG_PID, &id);
        report_id(run, "ov7670_pid", st, id, OV7670_PID);
        id = 0;
        st = ov7670_read_reg(&cam, OV7670_REG_VER, &id);
        report_id(run, "ov7670_ver", st, id, OV7670_VER);
    }

    if ((which & SELFTEST_ID_FLASH) != 0U) {
        /* Identification only: erasing on every boot would wear the flash. */
        w25q_id_t jedec = { 0 };
        st = w25q_read_id(&flash, &jedec);
        if (st == BUS_OK && (jedec.manufacturer != W25Q32_JEDEC_MANUFACTURER ||
                             jedec.memory_type != W25Q32_JEDEC_TYPE ||
                             jedec.capacity != W25Q32_JEDEC_CAPACITY)) {
            st = BUS_ERR_ID;
        }
        char details[40];
        (void)snprintf(details, sizeof details, ",jedec=%02X%02X%02X,exp=%02X%02X%02X",
                       jedec.manufacturer, jedec.memory_type, jedec.capacity,
                       W25Q32_JEDEC_MANUFACTURER, W25Q32_JEDEC_TYPE, W25Q32_JEDEC_CAPACITY);
        report(run, "w25q32", st, details);
    }
}

unsigned selftest_ids(const selftest_env_t *env, unsigned which)
{
    run_t run = { .env = env, .pass = 0, .fail = 0 };
    bool ok[3] = { false, false, false };
    identify(&run, which, ok);
    return run.fail;
}

unsigned selftest_run(const selftest_env_t *env)
{
    run_t run = { .env = env, .pass = 0, .fail = 0 };
    bool ok[3] = { false, false, false };

    /* Phase 1: identification only (same order as the bring-up firmware). */
    identify(&run, SELFTEST_ID_ALL, ok);

    /* Phase 2: data of every identified sensor. */
    check_lsm303d(&run, ok[0]);
    check_l3gd20(&run, ok[1]);
    check_bmp180(&run, ok[2]);

    const selftest_count_t c = { run.pass, run.fail };
    selftest_summary(env, &c);
    return run.fail;
}

void selftest_run_i2c(const selftest_env_t *env, selftest_count_t *c)
{
    run_t run = { .env = env, .pass = 0, .fail = 0 };
    bool ok[3] = { false, false, false };
    identify(&run, SELFTEST_ID_GY89 | SELFTEST_ID_CAMERA, ok);
    check_lsm303d(&run, ok[0]);
    check_l3gd20(&run, ok[1]);
    check_bmp180(&run, ok[2]);
    c->pass += run.pass;
    c->fail += run.fail;
}

void selftest_run_flash(const selftest_env_t *env, selftest_count_t *c)
{
    run_t run = { .env = env, .pass = 0, .fail = 0 };
    bool ok[3] = { false, false, false };
    identify(&run, SELFTEST_ID_FLASH, ok);
    c->pass += run.pass;
    c->fail += run.fail;
}

void selftest_summary(const selftest_env_t *env, const selftest_count_t *c)
{
    print(env, "SELFTEST,summary,%s,pass=%u,fail=%u", c->fail == 0U ? "OK" : "FAIL", c->pass,
          c->fail);
}
