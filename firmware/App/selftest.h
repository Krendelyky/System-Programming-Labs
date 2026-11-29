/*
 * Bring-up self-test (LR2 task 4.2). Output format: docs/contracts.md, section 4.
 *
 *   SELFTEST,<device>,<OK|FAIL|SKIP>[,<key>=<value>]...
 *   SELFTEST,summary,<OK|FAIL>,pass=<n>,fail=<m>
 *
 * Phase 1 reads only the identification registers, in the same order and with
 * the same bus traffic as the LR2 bring-up firmware, so logic analyzer
 * captures of the boot stay comparable. Phase 2 initialises each identified
 * device and checks that its data is physically plausible.
 */
#ifndef APP_SELFTEST_H
#define APP_SELFTEST_H

#include "bus.h"

typedef struct {
    const i2c_bus_t *i2c;     /* GY-89 sensors and OV7670 SCCB */
    const spi_dev_t *flash;   /* W25Q32 */
    const sys_clock_t *clk;
    void (*print)(void *ctx, const char *line); /* line without terminator */
    void *print_ctx;
} selftest_env_t;

/* Lists every 7-bit address that acknowledges a one-byte read. Returns the count. */
unsigned selftest_scan_i2c(const selftest_env_t *env);

/* Prints one line per check and the summary. Returns the number of failed checks. */
unsigned selftest_run(const selftest_env_t *env);

#endif /* APP_SELFTEST_H */
