/*
 * UART console for reproducible logic-analyzer captures (LR2 task 4.3).
 * Each command starts one kind of bus transaction; DBG_MARKER is high while it
 * runs, so the analyzer can trigger on it. Lines starting with CAP, are
 * machine-readable, in the same CSV style as SELFTEST, (docs/contracts.md).
 *
 * Commands: help, selftest, i2c, sccb, spi_id, spi_write, bad_addr,
 *           spi_slow, spi_fast, cam_clk <0..63>, snap (160x120 frame as hex),
 *           cam_exp (exposure x gain of the camera, FR-08), uart.
 * Product (FR-11): config, mode cargo|site, set <name> <value>, arm, disarm,
 *           seal <password>, unseal <password>. Replies start with CFG,.
 * Reports:  log (journal, newest first), dump <n> (snapshot of record n as hex),
 *           stats (STAT, LOAD and COUNT lines), stats_reset, mem (RAM use,
 *           MEM line). LR5: log, dump, spi_id, spi_write and the product
 *           commands use the flash: the Journal AO runs them (flash_cmd.h) and
 *           prints their reply after the prompt, one line per credit.
 */
#ifndef APP_CLI_H
#define APP_CLI_H

#include <stdbool.h>

#include "button.h"
#include "qpc.h"
#include "journal.h"
#include "sensors.h"
#include "sched.h"
#include "settings.h"
#include "snapshot.h"

/* What the product commands act on. */
typedef struct {
    settings_t *settings;
    w25q_t *flash;          /* NULL: settings are not stored */
    journal_t *journal;
    sched_t *sched;
    snapshot_t *snapshot;   /* without the Camera AO, snap reads into its frame */
    sensors_t *sensors;
    const volatile uint32_t *events_dropped; /* events lost on the way to the journal */
    const button_t *button; /* NULL: no button counters in stats */
} cli_product_t;

/* Connects the product commands; without it they answer err=UNAVAILABLE. */
void cli_bind(const cli_product_t *product);

/* Prints the "console ready" banner and prompt. */
void cli_start(void);

/* LR5: one typed line from the Console AO (edited by the USART2 interrupt):
 * echo, the command, new prompt. A too long line is refused, not run. */
void cli_line(const char *text, bool too_long);

/* LR5 step 8: the reply event of another AO to a command (SNAP_DONE of the
 * Camera), printed after the prompt like the replies of the Journal. */
void cli_event(QEvt const *e);

/* Runs one command line (no terminator). Unknown commands print a hint. */
void cli_exec(const char *line);

#endif /* APP_CLI_H */
