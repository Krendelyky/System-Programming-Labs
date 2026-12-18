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

/* Identification groups for selftest_ids(). */
#define SELFTEST_ID_GY89   0x1U /* lsm303d, l3gd20, bmp180 */
#define SELFTEST_ID_CAMERA 0x2U /* ov7670_pid, ov7670_ver */
#define SELFTEST_ID_FLASH  0x4U /* w25q32 */
#define SELFTEST_ID_ALL    0x7U

/* Phase 1 only, for the groups in which (no summary line). Returns the failures.
 * The console commands i2c and sccb use it to repeat the ID reads on demand. */
unsigned selftest_ids(const selftest_env_t *env, unsigned which);

/* Prints one line per check and the summary. Returns the number of failed checks. */
unsigned selftest_run(const selftest_env_t *env);

/* LR5: the start-up runs the self-test in the owners of the buses: I2cBus the
 * I2C part, the Journal the flash part, and the Controller prints the summary
 * of both. The lines are those of selftest_run(); only the w25q32 line moves
 * after the data lines of the sensors. */
typedef struct {
    unsigned pass, fail;
} selftest_count_t;

/* Phase 1 of the GY-89 and the camera, phase 2 of the sensors; adds to c. */
void selftest_run_i2c(const selftest_env_t *env, selftest_count_t *c);

/* The JEDEC ID of the W25Q32; adds to c. */
void selftest_run_flash(const selftest_env_t *env, selftest_count_t *c);

/* SELFTEST,summary of the counts. */
void selftest_summary(const selftest_env_t *env, const selftest_count_t *c);

#endif /* APP_SELFTEST_H */
