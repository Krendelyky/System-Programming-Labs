#include "cli.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "bmp180.h"
#include "crc32.h"
#include "marker.h"
#include "metrics.h"
#include "os.h"
#include "ov7670.h"
#include "selftest.h"
#include "w25q.h"

#define LINE_MAX 32U

/* Last 4 KiB sector of the W25Q32: the only place the console ever erases. */
#define FLASH_TEST_ADDR  0x3FF000UL
#define FLASH_TEST_LEN   16U
#define FLASH_TEST_FIRST 0xA0U

#define BMP180_REG_CALIB 0xAAU
#define BMP180_CALIB_LEN 22U

/* No device answers here (docs/pinout.md): used to show a NACK on purpose. */
#define BAD_I2C_ADDR 0x50U

/* SPI2 dividers (APB1 42 MHz): 4 -> 10.5 MHz, 32 -> 1.3125 MHz for the analyzer. */
#define SPI_DIV_FAST 4U
#define SPI_DIV_SLOW 32U

static char line_buf[LINE_MAX];
static unsigned line_len;
static size_t line_excess; /* characters that did not fit */
static cli_product_t product;

static void out_raw(const char *s)
{
    board_console_write(s, strlen(s));
}

/* The line and its CR LF in one write: under the OS other tasks print too, and
 * the console mutex keeps one write together (LR4). */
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

/* LR4: the detectors run in the IMU task, which may preempt the console in the
 * middle of the memset: the reset is done whole, in a critical section. */
static void reset_detectors(void)
{
    os_critical_enter();
    monitor_reset(product.monitor);
    os_critical_exit();
}

/* LR4: the journal writer runs in a task of its own. A command that uses the
 * flash holds the journal lock until it ends (cli_exec), so no erase or program
 * starts between its transactions. */
static bool flash_held;

static void flash_begin(void)
{
    if (product.flash_lock != NULL && !flash_held) {
        flash_held = os_mutex_take(product.flash_lock, OS_WAIT_FOREVER);
    }
}

static void flash_end(void)
{
    if (flash_held) {
        flash_held = false;
        os_mutex_give(product.flash_lock);
    }
}

/* The console shares the flash with the journal writer. */
static void wait_for_flash(void)
{
    flash_begin();
    if (product.journal != NULL) {
        (void)journal_wait(product.journal);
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

static void cmd_spi_id(void)
{
    w25q_t flash = { .spi = board_spi_flash(), .clk = board_clock() };
    w25q_id_t id = { 0 };
    wait_for_flash();
    bus_status_t st = w25q_read_id(&flash, &id);
    if (st == BUS_OK &&
        (id.manufacturer != W25Q32_JEDEC_MANUFACTURER || id.memory_type != W25Q32_JEDEC_TYPE ||
         id.capacity != W25Q32_JEDEC_CAPACITY)) {
        st = BUS_ERR_ID;
    }
    out("CAP,w25q32_jedec,%s,jedec=%02X%02X%02X", cap_status(st), id.manufacturer,
        id.memory_type, id.capacity);
}

/* WREN -> sector erase -> WREN -> page program 16 bytes -> read back and compare. */
static void cmd_spi_write(void)
{
    w25q_t flash = { .spi = board_spi_flash(), .clk = board_clock() };
    uint8_t pattern[FLASH_TEST_LEN], back[FLASH_TEST_LEN] = { 0 };
    for (unsigned i = 0; i < FLASH_TEST_LEN; i++) {
        pattern[i] = (uint8_t)(FLASH_TEST_FIRST + i);
    }

    wait_for_flash();
    bus_status_t st = w25q_sector_erase(&flash, FLASH_TEST_ADDR);
    if (st == BUS_OK) {
        st = w25q_page_program(&flash, FLASH_TEST_ADDR, pattern, sizeof pattern);
    }
    if (st == BUS_OK) {
        st = w25q_read(&flash, FLASH_TEST_ADDR, back, sizeof back);
    }
    if (st == BUS_OK && memcmp(back, pattern, sizeof back) != 0) {
        st = BUS_ERR_DATA;
    }

    char data[2 * FLASH_TEST_LEN + 1];
    hex(data, back, sizeof back);
    if (st == BUS_OK) {
        out("CAP,w25q32_write,OK,addr=0x%06lX,read=%s", (unsigned long)FLASH_TEST_ADDR, data);
    } else {
        out("CAP,w25q32_write,FAIL,addr=0x%06lX,read=%s,err=%s", (unsigned long)FLASH_TEST_ADDR,
            data, bus_status_str(st));
    }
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
static void print_state(void)
{
    const settings_t *s = product.settings;
    out("CFG,OK,mode=%s,armed=%u,sealed=%u", s->cfg.mode == MODE_SITE ? "site" : "cargo",
        (unsigned)s->cfg.armed, (unsigned)s->sealed);
}

static void cmd_config(void)
{
    print_state();
    if (product.settings->locked) {
        out("CFG,WARN,settings not read, locked");
    }
    const char *name;
    int32_t value;
    for (size_t i = 0; settings_value_at(product.settings, i, &name, &value); i++) {
        out("CFG,%s=%ld", name, (long)value);
    }
}

/* Reports the outcome of a change and stores it. restart: the detectors have to
 * forget the old pose and history. */
static void apply(set_status_t st, bool restart)
{
    if (st != SET_OK) {
        out("CFG,FAIL,err=%s", settings_status_str(st));
        return;
    }
    if (restart) {
        reset_detectors();
    }
    const bus_status_t saved =
        product.flash != NULL ? settings_save(product.settings, product.flash) : BUS_ERR_IO;
    if (saved != BUS_OK) {
        out("CFG,WARN,not stored,err=%s", bus_status_str(saved));
    }
    print_state();
}

static void cmd_set(const char *args)
{
    char name[LINE_MAX];
    const char *space = strchr(args, ' ');
    if (space == NULL) {
        out("CFG,FAIL,err=%s", settings_status_str(SET_UNKNOWN));
        return;
    }
    const size_t n = (size_t)(space - args);
    memcpy(name, args, n);
    name[n] = '\0';
    char *end = NULL;
    const long value = strtol(space + 1, &end, 10);
    if (end == space + 1 || *end != '\0') {
        out("CFG,FAIL,err=%s", settings_status_str(SET_RANGE));
        return;
    }
    apply(settings_set_value(product.settings, name, (int32_t)value), false);
}

/* --------------------------------------------------------------- reports */
#define DUMP_LINE 32U

static void cmd_log(void)
{
    journal_t *j = product.journal;
    if (!j->ok) {
        out("LOG,FAIL,err=UNAVAILABLE");
        return;
    }
    const uint32_t count = journal_count(j);
    out("LOG,count=%lu", (unsigned long)count);
    for (uint32_t n = 0; n < count; n++) {
        journal_record_t r;
        const bus_status_t st = journal_get(j, n, &r);
        if (st != BUS_OK) {
            out("LOG,n=%lu,FAIL,err=%s", (unsigned long)n, bus_status_str(st));
            continue;
        }
        char event[96];
        event_format(event, sizeof event, &r.event);
        out("LOG,n=%lu,seq=%lu,image=%lu,%s", (unsigned long)n, (unsigned long)r.seq,
            (unsigned long)r.image_len, event);
    }
}

/* Snapshot of record n: "D,<offset>,<hex>" lines, then the CRC check of what
 * was read against the CRC in the record header. */
static void cmd_dump(const char *arg)
{
    char *end = NULL;
    const unsigned long n = strtoul(arg, &end, 10);
    journal_record_t r;
    bus_status_t st = BUS_ERR_PARAM;
    if (end != arg && *end == '\0' && product.journal->ok) {
        st = journal_get(product.journal, (uint32_t)n, &r);
    }
    if (st != BUS_OK) {
        out("DUMP,FAIL,err=%s", bus_status_str(st));
        return;
    }
    out("DUMP,n=%lu,len=%lu,crc=%08lX", n, (unsigned long)r.image_len,
        (unsigned long)r.image_crc);
    uint32_t crc = 0;
    for (uint32_t offset = 0; offset < r.image_len && st == BUS_OK; offset += DUMP_LINE) {
        uint8_t data[DUMP_LINE];
        const uint32_t left = r.image_len - offset;
        const size_t len = left < DUMP_LINE ? left : DUMP_LINE;
        st = journal_read_image(product.journal, &r, offset, data, len);
        if (st == BUS_OK) {
            crc = crc32_update(crc, data, len);
            char text[2 * DUMP_LINE + 1];
            hex(text, data, len);
            out("D,%05lX,%s", (unsigned long)offset, text);
        }
    }
    if (st == BUS_OK && crc != r.image_crc) {
        st = BUS_ERR_DATA;
    }
    out("DUMP,end,%s", bus_status_str(st));
}

static void cmd_stats(void)
{
    sched_report(product.sched, print_line, NULL);
    out("COUNT sensor_errors=%lu events_dropped=%lu rx_lost=%lu",
        (unsigned long)product.sensors->errors, (unsigned long)product.events->dropped,
        (unsigned long)board_console_overflows());
    out("COUNT journal_written=%lu journal_dropped=%lu journal_errors=%lu",
        (unsigned long)product.journal->written, (unsigned long)product.journal->dropped,
        (unsigned long)product.journal->errors);
    out("COUNT snap_taken=%lu snap_limited=%lu snap_busy=%lu snap_failed=%lu",
        (unsigned long)product.snapshot->taken, (unsigned long)product.snapshot->limited,
        (unsigned long)product.snapshot->busy, (unsigned long)product.snapshot->failed);
    if (product.button != NULL) {
        const button_t *b = product.button;
        out("COUNT button_presses=%lu button_handled=%lu button_lost=%lu button_bounces=%lu "
            "button_latency_max_us=%lu",
            (unsigned long)b->presses, (unsigned long)b->handled, (unsigned long)b->lost,
            (unsigned long)b->bounces, (unsigned long)b->latency_max_us);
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
        flash_begin();
        cmd_log();
    } else if (strcmp(s, "stats") == 0) {
        cmd_stats();
    } else if (strcmp(s, "stats_reset") == 0) {
        sched_reset_stats(product.sched);
        out("STAT,reset");
    } else {
        flash_begin();
        cmd_dump(s + 5);
    }
    return true;
}

/* Settings that could not be read are tried again before the next command. */
static void retry_locked_settings(void)
{
    if (!product.settings->locked || product.flash == NULL) {
        return;
    }
    wait_for_flash();
    if (settings_open(product.settings, product.flash, board_spi_flash(), board_clock()) ==
        BUS_OK) {
        reset_detectors();
    }
}

/* True if s is a product command. */
static bool product_command(const char *s)
{
    const bool known = strcmp(s, "config") == 0 || strcmp(s, "arm") == 0 ||
                       strcmp(s, "disarm") == 0 || strncmp(s, "mode ", 5) == 0 ||
                       strncmp(s, "set ", 4) == 0 || strncmp(s, "seal ", 5) == 0 ||
                       strncmp(s, "unseal ", 7) == 0;
    if (!known) {
        return false;
    }
    if (product.settings == NULL) {
        out("CFG,FAIL,err=UNAVAILABLE");
        return true;
    }
    flash_begin(); /* the settings live in the same chip */
    retry_locked_settings();
    if (strcmp(s, "config") == 0) {
        cmd_config();
    } else if (strcmp(s, "arm") == 0) {
        apply(settings_set_armed(product.settings, true), true);
    } else if (strcmp(s, "disarm") == 0) {
        apply(settings_set_armed(product.settings, false), true);
    } else if (strcmp(s, "mode cargo") == 0) {
        apply(settings_set_mode(product.settings, MODE_CARGO), true);
    } else if (strcmp(s, "mode site") == 0) {
        apply(settings_set_mode(product.settings, MODE_SITE), true);
    } else if (strncmp(s, "mode ", 5) == 0) {
        out("CFG,FAIL,err=%s", settings_status_str(SET_UNKNOWN));
    } else if (strncmp(s, "set ", 4) == 0) {
        cmd_set(s + 4);
    } else if (strncmp(s, "seal ", 5) == 0) {
        apply(settings_seal(product.settings, s + 5), false);
    } else {
        apply(settings_unseal(product.settings, s + 7), false);
    }
    return true;
}

/* ------------------------------------------------------------------ public */
void cli_bind(const cli_product_t *p)
{
    product = p != NULL ? *p : (cli_product_t){ 0 };
}

static void cmd_selftest(void)
{
    wait_for_flash();
    const selftest_env_t e = env();
    (void)selftest_run(&e);
    if (product.sensors != NULL) {
        sensors_restart_baro(product.sensors); /* the self-test measured too */
    }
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
        cmd_spi_id();
    } else if (strcmp(s, "spi_write") == 0) {
        cmd_spi_write();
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
    flash_end();

    marker_release();
}

void cli_start(void)
{
    line_len = 0;
    line_excess = 0;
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

/* Returns true when the byte completed a line and a command ran. */
static bool take_byte(int c)
{
    if (c == '\r' || c == '\n') {
        if (line_len == 0U && c == '\n') {
            return false; /* second half of CR LF */
        }
        line_buf[line_len] = '\0';
        if (line_excess != 0U) {
            /* Running the part that fitted would do something else than asked.
             * Not echoed: it may be a password. */
            out("line too long, ignored");
        } else {
            echo(line_buf); /* the whole line: per-char echo loses RX bytes at 115200 */
            cli_exec(line_buf);
        }
        line_len = 0;
        line_excess = 0;
        out_raw("> ");
        return true;
    }
    if (c == 8 || c == 127) {
        if (line_excess != 0U) {
            line_excess--;
        } else if (line_len > 0U) {
            line_len--;
        }
    } else if (c >= 32 && c < 127) {
        if (line_len < LINE_MAX - 1U) {
            line_buf[line_len++] = (char)c;
        } else {
            line_excess++;
        }
    }
    return false;
}

bool cli_poll(void)
{
    bool received = false;
    for (unsigned i = 0; i < LINE_MAX; i++) {
        int c = board_console_getc(0);
        if (c < 0) {
            break;
        }
        received = true;
        if (take_byte(c)) {
            break; /* one command per pass: the other tasks get their turn */
        }
    }
    return received;
}
