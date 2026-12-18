#include "cli.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "bmp180.h"
#include "console.h"
#include "controller.h"
#include "env.h"
#include "flash_cmd.h"
#include "journal_ao.h"
#include "marker.h"
#include "metrics.h"
#include "ov7670.h"
#include "selftest.h"

#define LINE_MAX BOARD_CONSOLE_LINE_MAX

#define BMP180_REG_CALIB 0xAAU
#define BMP180_CALIB_LEN 22U

/* No device answers here (docs/pinout.md): used to show a NACK on purpose. */
#define BAD_I2C_ADDR 0x50U

/* SPI2 dividers (APB1 42 MHz): 4 -> 10.5 MHz, 32 -> 1.3125 MHz for the analyzer. */
#define SPI_DIV_FAST 4U
#define SPI_DIV_SLOW 32U

static cli_product_t product;

/* LR5: the commands run in the Console AO, the only writer of the transmit
 * ring: their output goes straight in, waiting while the ring is full. The
 * PRINTs of other tasks wait in the Console queue meanwhile, so a reply is
 * never split by them. */
static void out_raw(const char *s)
{
    console_reply(s, strlen(s));
}

/* The line and its CR LF in one piece. */
__attribute__((format(printf, 1, 2)))
static void out(const char *fmt, ...)
{
    char buf[162];
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(buf, sizeof buf - 2U, fmt, args);
    va_end(args);
    size_t len = n < 0 ? 0U : (size_t)n;
    if (len > sizeof buf - 3U) {
        len = sizeof buf - 3U; /* what vsnprintf kept */
    }
    buf[len] = '\r';
    buf[len + 1U] = '\n';
    buf[len + 2U] = '\0';
    out_raw(buf);
}

static void print_line(void *ctx, const char *line)
{
    (void)ctx;
    out("%s", line);
}

static selftest_env_t env(void)
{
    return (selftest_env_t){
        .i2c = board_i2c_sensors(),
        .flash = board_spi_flash(),
        .clk = board_clock(),
        .print = print_line,
        .print_ctx = NULL,
    };
}

/* "A0A1..." for CAP lines. buf must hold 2 * n + 1 bytes. */
static void hex(char *buf, const uint8_t *data, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        (void)snprintf(&buf[2 * i], 3, "%02X", data[i]);
    }
    buf[2 * n] = '\0';
}

static const char *cap_status(bus_status_t st)
{
    return st == BUS_OK ? "OK" : "FAIL";
}

/* LR5: the flash belongs to the Journal AO: a command that uses it is sent
 * there, and its reply comes from the Journal, after the prompt. */
static void flash_command(flash_cmd_op_t op, const char *arg)
{
    if (!journal_command(op, arg)) {
        out("journal busy, command dropped");
    }
}

/* ---------------------------------------------------------------- commands */
static void cmd_help(void)
{
    out("commands: help, selftest, i2c, sccb, spi_id, spi_write, bad_addr,");
    out("          spi_slow (/32), spi_fast (/4), cam_clk <0..63>, snap, cam_exp,");
    out("          uart");
    out("          config, mode cargo|site, set <name> <value>, arm, disarm,");
    out("          seal <password>, unseal <password>");
    out("          log, dump <n>, stats, stats_reset, mem, tasks, trace, swcost, tickcost");
}

/* IDs of the GY-89 sensors, then a multi-byte read: the 22 BMP180 calibration bytes. */
static void cmd_i2c(void)
{
    const selftest_env_t e = env();
    (void)selftest_ids(&e, SELFTEST_ID_GY89);

    uint8_t cal[BMP180_CALIB_LEN] = { 0 };
    bus_status_t st = i2c_read_regs(e.i2c, BOARD_ADDR_BMP180, BMP180_REG_CALIB, cal, sizeof cal);
    char data[2 * BMP180_CALIB_LEN + 1];
    hex(data, cal, sizeof cal);
    out("CAP,bmp180_calib,%s,data=%s", cap_status(st), data);
}

static void cmd_sccb(void)
{
    const selftest_env_t e = env();
    (void)selftest_ids(&e, SELFTEST_ID_CAMERA);
}

/* Deliberate anomaly: an address with no device on the bus -> NACK. */
static void cmd_bad_addr(void)
{
    const i2c_bus_t *bus = board_i2c_sensors();
    const uint8_t dummy = 0x00;
    bus_status_t st = bus->write(bus->ctx, BAD_I2C_ADDR, &dummy, 1);
    out("CAP,i2c_bad_addr,%s,addr=0x%02X,err=%s", st == BUS_OK ? "UNEXPECTED_ACK" : "NACK",
        BAD_I2C_ADDR, bus_status_str(st));
}

static void cmd_spi_speed(uint16_t div)
{
    bus_status_t st = board_spi_flash_set_clock_div(div);
    out("CAP,spi2_speed,%s,prescaler=%u", cap_status(st), (unsigned)div);
}

/* OV7670 CLKRC: internal clock = XCLK / (n + 1); slows PCLK for the analyzer. */
static void cmd_cam_clk(const char *arg)
{
    char *end = NULL;
    unsigned long n = strtoul(arg, &end, 0);
    if (end == arg || *end != '\0' || n > 0x3FUL) {
        out("CAP,ov7670_clkrc,FAIL,err=%s", bus_status_str(BUS_ERR_PARAM));
        return;
    }
    ov7670_t cam = { .bus = board_i2c_sensors(), .addr = BOARD_ADDR_OV7670 };
    uint8_t v = 0;
    bus_status_t st = ov7670_write_reg(&cam, OV7670_REG_CLKRC, (uint8_t)n);
    if (st == BUS_OK) {
        st = ov7670_read_reg(&cam, OV7670_REG_CLKRC, &v);
    }
    if (st == BUS_OK && v != (uint8_t)n) {
        st = BUS_ERR_DATA;
    }
    out("CAP,ov7670_clkrc,%s,clkrc=0x%02X", cap_status(st), v);
}

/* Exposure and gain of the automatic control: their product grows as the
 * scene gets darker (FR-08). */
static void cmd_cam_exp(void)
{
    const ov7670_t cam = { .bus = board_i2c_sensors(), .addr = BOARD_ADDR_OV7670 };
    ov7670_exposure_t e = { 0 };
    const bus_status_t st = ov7670_read_exposure(&cam, &e);
    const uint32_t gain = ov7670_gain_x16(e.gain);
    out("CAP,cam_exp,%s,exposure=%u,gain=0x%03X,gain_x16=%lu,product=%lu", cap_status(st),
        (unsigned)e.exposure, (unsigned)e.gain, (unsigned long)gain,
        (unsigned long)((uint32_t)e.exposure * gain));
}

/* One 160x120 frame, as the snapshot of an incident stores it, dumped as
 * IMG,<w>,<h> + one hex line per row + IMG_END (tools/cam_snap.py makes a PNG).
 * Blocks the loop for the frame (up to 0.8 s) and ~5 s of UART output. */
static uint8_t snap_buf[SNAPSHOT_SIZE];

static void cmd_snap(void)
{
    board_cam_frame_info_t info;
    const bus_status_t st = board_camera_read(snap_buf, sizeof snap_buf, 4U, &info);
    out("CAP,cam_snap,%s,w=%u,h=%u,wait_us=%lu,frame_us=%lu,lines=%u,bytes_min=%u,"
        "bytes_max=%u,vsync_glitch=%u,err=%s",
        cap_status(st), SNAPSHOT_WIDTH, SNAPSHOT_HEIGHT, (unsigned long)info.wait_us,
        (unsigned long)info.frame_us, (unsigned)info.lines, (unsigned)info.bytes_min,
        (unsigned)info.bytes_max, (unsigned)info.vsync_glitches, bus_status_str(st));
    if (st != BUS_OK) {
        return;
    }
    static const char hex[] = "0123456789ABCDEF";
    char row[SNAPSHOT_WIDTH * 2U + 3U];
    out("IMG,%u,%u", SNAPSHOT_WIDTH, SNAPSHOT_HEIGHT);
    for (unsigned r = 0; r < SNAPSHOT_HEIGHT; r++) {
        const uint8_t *p = &snap_buf[r * SNAPSHOT_WIDTH];
        for (unsigned i = 0; i < SNAPSHOT_WIDTH; i++) {
            row[2U * i] = hex[p[i] >> 4];
            row[2U * i + 1U] = hex[p[i] & 0x0FU];
        }
        row[2U * SNAPSHOT_WIDTH] = '\r';
        row[2U * SNAPSHOT_WIDTH + 1U] = '\n';
        row[2U * SNAPSHOT_WIDTH + 2U] = '\0';
        out_raw(row);
    }
    out("IMG_END");
}

/* ------------------------------------------------------- product commands */
/* --------------------------------------------------------------- reports */
static void cmd_stats(void)
{
    sched_report(product.sched, print_line, NULL);
    out("COUNT sensor_errors=%lu events_dropped=%lu rx_lost=%lu print_lost=%lu",
        (unsigned long)product.sensors->errors, (unsigned long)*product.events_dropped,
        (unsigned long)board_console_overflows(), (unsigned long)console_print_lost());
    out("COUNT journal_written=%lu journal_dropped=%lu journal_errors=%lu",
        (unsigned long)product.journal->written,
        (unsigned long)(product.journal->dropped + journal_requests_lost()),
        (unsigned long)product.journal->errors);
    out("COUNT snap_taken=%lu snap_limited=%lu snap_busy=%lu snap_failed=%lu",
        (unsigned long)product.snapshot->taken, (unsigned long)product.snapshot->limited,
        (unsigned long)product.snapshot->busy, (unsigned long)product.snapshot->failed);
    if (product.button != NULL) {
        const button_t *b = product.button;
        out("COUNT button_presses=%lu button_handled=%lu button_lost=%lu button_bounces=%lu "
            "button_latency_max_us=%lu",
            (unsigned long)b->presses, (unsigned long)b->handled,
            (unsigned long)board_button_lost(), (unsigned long)b->bounces,
            (unsigned long)b->latency_max_us);
    }
}

/* RAM use: static data, heap and the deepest stack since boot (stack painting). */
static void cmd_mem(void)
{
    board_mem_t m;
    board_mem_read(&m);
    out("MEM static=%lu heap=%lu stack_reserved=%lu stack_used=%lu stack_free=%lu",
        (unsigned long)m.static_bytes, (unsigned long)m.heap_bytes,
        (unsigned long)m.stack_reserved, (unsigned long)m.stack_used,
        (unsigned long)m.stack_free);
}

static bool report_command(const char *s)
{
    const bool known = strcmp(s, "log") == 0 || strncmp(s, "dump ", 5) == 0 ||
                       strcmp(s, "stats") == 0 || strcmp(s, "stats_reset") == 0;
    if (!known) {
        return false;
    }
    if (product.journal == NULL || product.sched == NULL) {
        out("CFG,FAIL,err=UNAVAILABLE");
    } else if (strcmp(s, "log") == 0) {
        flash_command(FLASH_CMD_LOG, NULL);
    } else if (strcmp(s, "stats") == 0) {
        cmd_stats();
    } else if (strcmp(s, "stats_reset") == 0) {
        sched_reset_stats(product.sched);
        out("STAT,reset");
    } else {
        flash_command(FLASH_CMD_DUMP, s + 5);
    }
    return true;
}

/* True if s is a product command: the settings live in the flash, the
 * Journal runs it (flash_cmd.c). */
static bool product_command(const char *s)
{
    if (!flash_cmd_is_settings(s)) {
        return false;
    }
    flash_command(FLASH_CMD_SETTINGS, s);
    return true;
}

/* ------------------------------------------------------------------ public */
void cli_bind(const cli_product_t *p)
{
    product = p != NULL ? *p : (cli_product_t){ 0 };
    const flash_cmd_product_t f = {
        .journal = product.journal,
        .settings = product.settings,
        .settings_flash = product.flash,
    };
    flash_cmd_bind(&f);
}

/* LR5: the I2C part here, the w25q32 line and the summary from the Journal,
 * the owner of the flash (a JEDEC read during an erase would fail). */
static void cmd_selftest(void)
{
    const selftest_env_t e = env();
    selftest_count_t c = { 0U, 0U };
    selftest_run_i2c(&e, &c);
    char counts[24];
    (void)snprintf(counts, sizeof counts, "%u %u", c.pass, c.fail);
    flash_command(FLASH_CMD_SELFTEST, counts);
    env_restart(); /* the self-test measured too: the BMP180 result is not ours */
}

void cli_exec(const char *s)
{
    marker_hold();

    if (strcmp(s, "help") == 0) {
        cmd_help();
    } else if (strcmp(s, "selftest") == 0) {
        cmd_selftest();
    } else if (strcmp(s, "i2c") == 0) {
        cmd_i2c();
    } else if (strcmp(s, "sccb") == 0) {
        cmd_sccb();
    } else if (strcmp(s, "spi_id") == 0) {
        flash_command(FLASH_CMD_SPI_ID, NULL);
    } else if (strcmp(s, "spi_write") == 0) {
        flash_command(FLASH_CMD_SPI_WRITE, NULL);
    } else if (strcmp(s, "bad_addr") == 0) {
        cmd_bad_addr();
    } else if (strcmp(s, "spi_slow") == 0) {
        cmd_spi_speed(SPI_DIV_SLOW);
    } else if (strcmp(s, "spi_fast") == 0) {
        cmd_spi_speed(SPI_DIV_FAST);
    } else if (strncmp(s, "cam_clk ", 8) == 0) {
        cmd_cam_clk(s + 8);
    } else if (strcmp(s, "snap") == 0) {
        cmd_snap();
    } else if (strcmp(s, "cam_exp") == 0) {
        cmd_cam_exp();
    } else if (strcmp(s, "uart") == 0) {
        out("CAP,uart,OK,text=UART 0123456789 ABCDEF");
    } else if (strcmp(s, "mem") == 0) {
        cmd_mem();
        metrics_heap(print_line, NULL);
    } else if (strcmp(s, "tasks") == 0) {
        metrics_tasks(print_line, NULL);
    } else if (strcmp(s, "trace") == 0) {
        metrics_trace(print_line, NULL);
    } else if (strcmp(s, "swcost") == 0) {
        metrics_switch_cost(print_line, NULL);
    } else if (strcmp(s, "tickcost") == 0) {
        metrics_tick_cost(print_line, NULL);
    } else if (s[0] != '\0' && !product_command(s) && !report_command(s)) {
        out("unknown command: %s (try help)", s);
    }

    marker_release();
}

void cli_start(void)
{
    out_raw("\r\n");
    out("console ready, type help");
    out_raw("> ");
}

/* Echo of a typed line, with passwords masked. */
static void echo(const char *s)
{
    if (strncmp(s, "seal ", 5) == 0) {
        out("seal ****");
    } else if (strncmp(s, "unseal ", 7) == 0) {
        out("unseal ****");
    } else {
        out("%s", s);
    }
}

void cli_line(const char *text, bool too_long)
{
    if (too_long) {
        /* Running the part that fitted would do something else than asked.
         * Not echoed: it may be a password. */
        out("line too long, ignored");
    } else {
        echo(text); /* the whole line: per-char echo loses RX bytes at 115200 */
        cli_exec(text);
    }
    out_raw("> ");
}
