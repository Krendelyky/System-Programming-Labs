/*
 * The flash commands of the console (LR5), moved out of cli.c so that the
 * owner of the flash runs them. The replies are the ones of LR4.
 */
#include "flash_cmd.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "controller.h"
#include "crc32.h"
#include "selftest.h"
#include "w25q.h"

/* Last 4 KiB sector of the W25Q32: the only place the console ever erases. */
#define FLASH_TEST_ADDR  0x3FF000UL
#define FLASH_TEST_LEN   16U
#define FLASH_TEST_FIRST 0xA0U

#define DUMP_LINE 32U

/* Stages of the replies that go on past the lines made by begin. */
enum { STAGE_LINES = 0, STAGE_RECORDS, STAGE_IMAGE, STAGE_VALUES, STAGE_DONE };

static flash_cmd_product_t product;

void flash_cmd_bind(const flash_cmd_product_t *p)
{
    product = p != NULL ? *p : (flash_cmd_product_t){ 0 };
}

__attribute__((format(printf, 2, 3)))
static void add_line(flash_cmd_t *c, const char *fmt, ...)
{
    if (c->line_count >= sizeof c->lines / sizeof c->lines[0]) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(c->lines[c->line_count], sizeof c->lines[0], fmt, args);
    va_end(args);
    c->line_count++;
}

/* "A0A1..." of n bytes; buf holds 2 * n + 1 bytes. */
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

/* A running erase or program of the journal would ignore the commands: wait.
 * In the Journal AO nothing runs here (a command starts only when the journal
 * rests); the host tests call the commands at any time. */
static void wait_for_flash(void)
{
    if (product.journal != NULL) {
        (void)journal_wait(product.journal);
    }
}

/* ------------------------------------------------------------------ spi */
static void spi_id(flash_cmd_t *c)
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
    add_line(c, "CAP,w25q32_jedec,%s,jedec=%02X%02X%02X", cap_status(st), id.manufacturer,
             id.memory_type, id.capacity);
}

/* WREN -> sector erase -> WREN -> page program 16 bytes -> read back and compare. */
static void spi_write(flash_cmd_t *c)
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
        add_line(c, "CAP,w25q32_write,OK,addr=0x%06lX,read=%s", (unsigned long)FLASH_TEST_ADDR,
                 data);
    } else {
        add_line(c, "CAP,w25q32_write,FAIL,addr=0x%06lX,read=%s,err=%s",
                 (unsigned long)FLASH_TEST_ADDR, data, bus_status_str(st));
    }
}

/* The SPI2 clock (APB1 42 MHz / div), between two steps of the journal. */
static void spi_speed(flash_cmd_t *c, const char *arg)
{
    const unsigned long div = arg != NULL ? strtoul(arg, NULL, 10) : 0UL;
    wait_for_flash();
    const bus_status_t st = board_spi_flash_set_clock_div((uint16_t)div);
    add_line(c, "CAP,spi2_speed,%s,prescaler=%lu", cap_status(st), div);
}

/* ------------------------------------------------------------- settings */
static void state_line(flash_cmd_t *c)
{
    const settings_t *s = product.settings;
    add_line(c, "CFG,OK,mode=%s,armed=%u,sealed=%u", s->cfg.mode == MODE_SITE ? "site" : "cargo",
             (unsigned)s->cfg.armed, (unsigned)s->sealed);
}

/* Settings that could not be read are tried again before the next command. */
static void retry_locked_settings(void)
{
    if (!product.settings->locked || product.settings_flash == NULL) {
        return;
    }
    wait_for_flash();
    if (settings_open(product.settings, product.settings_flash, board_spi_flash(),
                      board_clock()) == BUS_OK) {
        controller_config(&product.settings->cfg, true);
    }
}

/* Reports the outcome of a change and stores it. restart: the detectors have
 * to forget the old pose and history. */
static void apply(flash_cmd_t *c, set_status_t st, bool restart)
{
    if (st != SET_OK) {
        add_line(c, "CFG,FAIL,err=%s", settings_status_str(st));
        return;
    }
    controller_config(&product.settings->cfg, restart);
    wait_for_flash();
    const bus_status_t saved = product.settings_flash != NULL
                                   ? settings_save(product.settings, product.settings_flash)
                                   : BUS_ERR_IO;
    if (saved != BUS_OK) {
        add_line(c, "CFG,WARN,not stored,err=%s", bus_status_str(saved));
    }
    state_line(c);
}

static void set_value(flash_cmd_t *c, const char *args)
{
    char name[FLASH_CMD_ARG_MAX];
    const char *space = strchr(args, ' ');
    const size_t n = space != NULL ? (size_t)(space - args) : 0U;
    if (space == NULL || n >= sizeof name) {
        add_line(c, "CFG,FAIL,err=%s", settings_status_str(SET_UNKNOWN));
        return;
    }
    memcpy(name, args, n);
    name[n] = '\0';
    char *end = NULL;
    const long value = strtol(space + 1, &end, 10);
    if (end == space + 1 || *end != '\0') {
        add_line(c, "CFG,FAIL,err=%s", settings_status_str(SET_RANGE));
        return;
    }
    apply(c, settings_set_value(product.settings, name, (int32_t)value), false);
}

bool flash_cmd_is_settings(const char *s)
{
    return strcmp(s, "config") == 0 || strcmp(s, "arm") == 0 || strcmp(s, "disarm") == 0 ||
           strncmp(s, "mode ", 5) == 0 || strncmp(s, "set ", 4) == 0 ||
           strncmp(s, "seal ", 5) == 0 || strncmp(s, "unseal ", 7) == 0;
}

static void settings_command(flash_cmd_t *c, const char *s)
{
    if (product.settings == NULL) {
        add_line(c, "CFG,FAIL,err=UNAVAILABLE");
        return;
    }
    retry_locked_settings();
    if (strcmp(s, "config") == 0) {
        state_line(c);
        if (product.settings->locked) {
            add_line(c, "CFG,WARN,settings not read, locked");
        }
        c->stage = STAGE_VALUES; /* the thresholds follow, one per line */
    } else if (strcmp(s, "arm") == 0) {
        apply(c, settings_set_armed(product.settings, true), true);
    } else if (strcmp(s, "disarm") == 0) {
        apply(c, settings_set_armed(product.settings, false), true);
    } else if (strcmp(s, "mode cargo") == 0) {
        apply(c, settings_set_mode(product.settings, MODE_CARGO), true);
    } else if (strcmp(s, "mode site") == 0) {
        apply(c, settings_set_mode(product.settings, MODE_SITE), true);
    } else if (strncmp(s, "mode ", 5) == 0) {
        add_line(c, "CFG,FAIL,err=%s", settings_status_str(SET_UNKNOWN));
    } else if (strncmp(s, "set ", 4) == 0) {
        set_value(c, s + 4);
    } else if (strncmp(s, "seal ", 5) == 0) {
        apply(c, settings_seal(product.settings, s + 5), false);
    } else {
        apply(c, settings_unseal(product.settings, s + 7), false);
    }
}

/* ------------------------------------------------------------ log, dump */
static void log_begin(flash_cmd_t *c)
{
    if (product.journal == NULL || !product.journal->ok) {
        add_line(c, "LOG,FAIL,err=UNAVAILABLE");
        return;
    }
    c->count = journal_count(product.journal);
    add_line(c, "LOG,count=%lu", (unsigned long)c->count);
    c->stage = STAGE_RECORDS;
}

static void log_line(flash_cmd_t *c, char *line, size_t size)
{
    const uint32_t n = c->index++;
    journal_record_t r;
    const bus_status_t st = journal_get(product.journal, n, &r);
    if (st != BUS_OK) {
        (void)snprintf(line, size, "LOG,n=%lu,FAIL,err=%s", (unsigned long)n, bus_status_str(st));
        return;
    }
    char event[FLASH_CMD_LINE_MAX];
    event_format(event, sizeof event, &r.event);
    (void)snprintf(line, size, "LOG,n=%lu,seq=%lu,image=%lu,%s", (unsigned long)n,
                   (unsigned long)r.seq, (unsigned long)r.image_len, event);
}

/* Snapshot of record n: "D,<offset>,<hex>" lines, then the CRC check of what
 * was read against the CRC in the record header. */
static void dump_begin(flash_cmd_t *c, const char *arg)
{
    char *end = NULL;
    const unsigned long n = arg != NULL ? strtoul(arg, &end, 10) : 0UL;
    bus_status_t st = BUS_ERR_PARAM;
    if (arg != NULL && end != arg && *end == '\0' && product.journal != NULL &&
        product.journal->ok) {
        st = journal_get(product.journal, (uint32_t)n, &c->record);
    }
    if (st != BUS_OK) {
        add_line(c, "DUMP,FAIL,err=%s", bus_status_str(st));
        return;
    }
    add_line(c, "DUMP,n=%lu,len=%lu,crc=%08lX", n, (unsigned long)c->record.image_len,
             (unsigned long)c->record.image_crc);
    c->st = BUS_OK;
    c->stage = STAGE_IMAGE;
}

/* One line of the picture; on a read error c->st says so and no line is made. */
static void dump_line(flash_cmd_t *c, char *line, size_t size)
{
    uint8_t data[DUMP_LINE];
    const uint32_t offset = c->index;
    const uint32_t left = c->record.image_len - offset;
    const size_t len = left < DUMP_LINE ? left : DUMP_LINE;
    c->st = journal_read_image(product.journal, &c->record, offset, data, len);
    c->index += (uint32_t)len;
    if (c->st != BUS_OK) {
        return;
    }
    c->crc = crc32_update(c->crc, data, len);
    char text[2 * DUMP_LINE + 1];
    hex(text, data, len);
    (void)snprintf(line, size, "D,%05lX,%s", (unsigned long)offset, text);
}

/* -------------------------------------------------------------- selftest */
static void selftest_line(void *ctx, const char *line)
{
    add_line(ctx, "%s", line);
}

/* The w25q32 line and the summary that adds the I2C part (arg). */
static void selftest_flash(flash_cmd_t *c, const char *arg)
{
    selftest_count_t count = { 0U, 0U };
    if (arg != NULL) {
        char *end = NULL;
        count.pass = (unsigned)strtoul(arg, &end, 10);
        count.fail = (unsigned)strtoul(end, NULL, 10);
    }
    const selftest_env_t env = {
        .i2c = NULL,
        .flash = board_spi_flash(),
        .clk = board_clock(),
        .print = selftest_line,
        .print_ctx = c,
    };
    wait_for_flash();
    selftest_run_flash(&env, &count);
    selftest_summary(&env, &count);
}

/* ---------------------------------------------------------------- cursor */
void flash_cmd_begin(flash_cmd_t *c, flash_cmd_op_t op, const char *arg)
{
    memset(c, 0, sizeof *c);
    c->op = op;
    switch (op) {
    case FLASH_CMD_LOG:
        log_begin(c);
        break;
    case FLASH_CMD_DUMP:
        dump_begin(c, arg);
        break;
    case FLASH_CMD_SPI_ID:
        spi_id(c);
        break;
    case FLASH_CMD_SPI_WRITE:
        spi_write(c);
        break;
    case FLASH_CMD_SETTINGS:
        settings_command(c, arg != NULL ? arg : "");
        break;
    case FLASH_CMD_SELFTEST:
        selftest_flash(c, arg);
        break;
    case FLASH_CMD_SPI_SPEED:
        spi_speed(c, arg);
        break;
    default:
        break;
    }
}

bool flash_cmd_next(flash_cmd_t *c, char *line, size_t size)
{
    if (c->line_next < c->line_count) {
        (void)snprintf(line, size, "%s", c->lines[c->line_next++]);
        return true;
    }
    switch (c->stage) {
    case STAGE_RECORDS:
        if (c->index < c->count) {
            log_line(c, line, size);
            return true;
        }
        break;
    case STAGE_IMAGE:
        if (c->st == BUS_OK && c->index < c->record.image_len) {
            dump_line(c, line, size);
            if (c->st == BUS_OK) {
                return true;
            }
        }
        if (c->st == BUS_OK && c->crc != c->record.image_crc) {
            c->st = BUS_ERR_DATA;
        }
        (void)snprintf(line, size, "DUMP,end,%s", bus_status_str(c->st));
        c->stage = STAGE_DONE;
        return true;
    case STAGE_VALUES: {
        const char *name;
        int32_t value;
        if (settings_value_at(product.settings, c->index, &name, &value)) {
            c->index++;
            (void)snprintf(line, size, "CFG,%s=%ld", name, (long)value);
            return true;
        }
        break;
    }
    default:
        break;
    }
    c->stage = STAGE_DONE;
    return false;
}
