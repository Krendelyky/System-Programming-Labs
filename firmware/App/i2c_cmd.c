/*
 * The I2C commands of the console, moved out of cli.c so that the owner of the
 * bus runs them (LR5 step 8). The replies are the ones of LR4.
 */
#include "i2c_cmd.h"

#include <stdarg.h>
#include <stdio.h>

#include "board.h"
#include "bmp180.h"
#include "ov7670.h"

#define BMP180_REG_CALIB 0xAAU
#define BMP180_CALIB_LEN 22U

/* No device answers here (docs/pinout.md): used to show a NACK on purpose. */
#define BAD_I2C_ADDR 0x50U

#define LINE_MAX 96U

typedef struct {
    i2c_cmd_print_t print;
    void *ctx;
} out_t;

__attribute__((format(printf, 2, 3)))
static void out(const out_t *o, const char *fmt, ...)
{
    char line[LINE_MAX];
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(line, sizeof line, fmt, args);
    va_end(args);
    o->print(o->ctx, line);
}

static const char *cap_status(bus_status_t st)
{
    return st == BUS_OK ? "OK" : "FAIL";
}

/* "A0A1..." for CAP lines. buf must hold 2 * n + 1 bytes. */
static void hex(char *buf, const uint8_t *data, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        (void)snprintf(&buf[2 * i], 3, "%02X", data[i]);
    }
    buf[2 * n] = '\0';
}

static selftest_env_t env(const i2c_bus_t *bus, const out_t *o)
{
    return (selftest_env_t){
        .i2c = bus,
        .flash = NULL,
        .clk = board_clock(),
        .print = o->print,
        .print_ctx = o->ctx,
    };
}

/* IDs of the GY-89 sensors, then a multi-byte read: the 22 BMP180 calibration bytes. */
static void ids(const i2c_bus_t *bus, const out_t *o)
{
    const selftest_env_t e = env(bus, o);
    (void)selftest_ids(&e, SELFTEST_ID_GY89);

    uint8_t cal[BMP180_CALIB_LEN] = { 0 };
    const bus_status_t st = i2c_read_regs(bus, BOARD_ADDR_BMP180, BMP180_REG_CALIB, cal, sizeof cal);
    char data[2 * BMP180_CALIB_LEN + 1];
    hex(data, cal, sizeof cal);
    out(o, "CAP,bmp180_calib,%s,data=%s", cap_status(st), data);
}

/* Deliberate anomaly: an address with no device on the bus -> NACK. */
static void bad_addr(const i2c_bus_t *bus, const out_t *o)
{
    const uint8_t dummy = 0x00;
    const bus_status_t st = bus->write(bus->ctx, BAD_I2C_ADDR, &dummy, 1);
    out(o, "CAP,i2c_bad_addr,%s,addr=0x%02X,err=%s", st == BUS_OK ? "UNEXPECTED_ACK" : "NACK",
        BAD_I2C_ADDR, bus_status_str(st));
}

/* OV7670 CLKRC: internal clock = XCLK / (n + 1); slows PCLK for the analyzer. */
static void cam_clk(const i2c_bus_t *bus, uint8_t n, const out_t *o)
{
    if (n > I2C_CMD_CLKRC_MAX) {
        out(o, "CAP,ov7670_clkrc,FAIL,err=%s", bus_status_str(BUS_ERR_PARAM));
        return;
    }
    const ov7670_t cam = { .bus = bus, .addr = BOARD_ADDR_OV7670 };
    uint8_t v = 0;
    bus_status_t st = ov7670_write_reg(&cam, OV7670_REG_CLKRC, n);
    if (st == BUS_OK) {
        st = ov7670_read_reg(&cam, OV7670_REG_CLKRC, &v);
    }
    if (st == BUS_OK && v != n) {
        st = BUS_ERR_DATA;
    }
    out(o, "CAP,ov7670_clkrc,%s,clkrc=0x%02X", cap_status(st), v);
}

/* Exposure and gain of the automatic control: their product grows as the
 * scene gets darker (FR-08). */
static void cam_exp(const i2c_bus_t *bus, const out_t *o)
{
    const ov7670_t cam = { .bus = bus, .addr = BOARD_ADDR_OV7670 };
    ov7670_exposure_t e = { 0 };
    const bus_status_t st = ov7670_read_exposure(&cam, &e);
    const uint32_t gain = ov7670_gain_x16(e.gain);
    out(o, "CAP,cam_exp,%s,exposure=%u,gain=0x%03X,gain_x16=%lu,product=%lu", cap_status(st),
        (unsigned)e.exposure, (unsigned)e.gain, (unsigned long)gain,
        (unsigned long)((uint32_t)e.exposure * gain));
}

void i2c_cmd_run(const i2c_bus_t *bus, i2c_cmd_op_t op, uint8_t arg, selftest_count_t *c,
                 i2c_cmd_print_t print, void *ctx)
{
    const out_t o = { .print = print, .ctx = ctx };
    switch (op) {
    case I2C_CMD_IDS:
        ids(bus, &o);
        break;
    case I2C_CMD_SCCB: {
        const selftest_env_t e = env(bus, &o);
        (void)selftest_ids(&e, SELFTEST_ID_CAMERA);
        break;
    }
    case I2C_CMD_BAD_ADDR:
        bad_addr(bus, &o);
        break;
    case I2C_CMD_CAM_CLK:
        cam_clk(bus, arg, &o);
        break;
    case I2C_CMD_CAM_EXP:
        cam_exp(bus, &o);
        break;
    case I2C_CMD_SELFTEST: {
        const selftest_env_t e = env(bus, &o);
        selftest_count_t none = { 0U, 0U };
        selftest_run_i2c(&e, c != NULL ? c : &none);
        break;
    }
    default:
        break;
    }
}
