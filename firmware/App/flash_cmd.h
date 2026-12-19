/*
 * Console commands that use the W25Q32 (LR5): log, dump <n>, spi_id,
 * spi_write, spi_slow / spi_fast (the SPI2 clock, step 8), the product settings (config, arm, disarm, mode, set, seal,
 * unseal; FR-11) and the flash part of selftest. They run where the flash is
 * owned: in the Journal AO on the board, directly in the host tests that run
 * no AO.
 *
 * A command is a cursor: flash_cmd_begin() does the work that changes
 * something (a setting stored, the test sector written) and flash_cmd_next()
 * hands out the reply one line at a time, reading the flash only for that
 * line. The Journal prints a line per credit of the Console
 * (docs/qp-design.md, "Вивід dump і log"), so a dump of 600 lines never
 * floods the Console queue.
 */
#ifndef APP_FLASH_CMD_H
#define APP_FLASH_CMD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "journal.h"
#include "settings.h"

/* Longest argument: a password or "set <name> <value>". */
#define FLASH_CMD_ARG_MAX 64U

/* Longest reply line, the D,<offset>,<hex> lines of dump included. */
#define FLASH_CMD_LINE_MAX 96U

typedef enum {
    FLASH_CMD_LOG = 0,
    FLASH_CMD_DUMP,     /* arg: record number */
    FLASH_CMD_SPI_ID,
    FLASH_CMD_SPI_WRITE,
    FLASH_CMD_SETTINGS, /* arg: the whole command line */
    FLASH_CMD_SELFTEST, /* arg: "<pass> <fail>" of the I2C part; w25q32 and summary */
    FLASH_CMD_SPI_SPEED, /* arg: the SPI2 prescaler, 2..256 */
    FLASH_CMD_COUNT
} flash_cmd_op_t;

/* What the commands work on; settings_flash NULL: settings are not stored. */
typedef struct {
    journal_t *journal;
    settings_t *settings;
    w25q_t *settings_flash;
} flash_cmd_product_t;

typedef struct {
    flash_cmd_op_t op;
    uint32_t index;  /* next record (log), offset (dump), setting (config) */
    uint32_t count;  /* records (log) */
    uint32_t n;      /* record number (dump) */
    journal_record_t record;
    uint32_t crc;
    bus_status_t st;
    uint8_t stage;   /* where the reply is */
    char lines[3][FLASH_CMD_LINE_MAX]; /* short replies, made by begin */
    uint8_t line_count, line_next;
} flash_cmd_t;

/** The product the commands act on (NULL: they answer err=UNAVAILABLE). */
void flash_cmd_bind(const flash_cmd_product_t *product);

/** The command is a product setting command (FLASH_CMD_SETTINGS). */
bool flash_cmd_is_settings(const char *line);

/** Starts a command. arg: see flash_cmd_op_t, may be NULL. */
void flash_cmd_begin(flash_cmd_t *c, flash_cmd_op_t op, const char *arg);

/** The next line of the reply (no CR LF) into line; false when the reply is over. */
bool flash_cmd_next(flash_cmd_t *c, char *line, size_t size);

#endif /* APP_FLASH_CMD_H */
