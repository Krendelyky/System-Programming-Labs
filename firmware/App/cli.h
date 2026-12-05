/*
 * UART console for reproducible logic-analyzer captures (LR2 task 4.3).
 * Each command starts one kind of bus transaction; DBG_MARKER is high while it
 * runs, so the analyzer can trigger on it. Lines starting with CAP, are
 * machine-readable, in the same CSV style as SELFTEST, (docs/contracts.md).
 *
 * Commands: help, selftest, i2c, sccb, spi_id, spi_write, bad_addr,
 *           spi_slow, spi_fast, cam_clk <0..63>, uart.
 */
#ifndef APP_CLI_H
#define APP_CLI_H

#include <stdbool.h>

/* Empties the line buffer and prints the "console ready" banner and prompt. */
void cli_start(void);

/* Takes the console bytes that have arrived, without waiting: editing, echo on
 * Enter, execution of at most one command, new prompt. True if any byte came. */
bool cli_poll(void);

/* Runs one command line (no terminator). Unknown commands print a hint. */
void cli_exec(const char *line);

#endif /* APP_CLI_H */
