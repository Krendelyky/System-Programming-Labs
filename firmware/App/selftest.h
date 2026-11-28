/*
 * Bring-up self-test. Prints one machine-readable line per device:
 *   SELFTEST;dev=<name>;status=<status>[;key=value...]
 * and a final line
 *   SELFTEST;summary;passed=<n>;failed=<n>
 */
#ifndef SELFTEST_H
#define SELFTEST_H

#include "bus.h"

typedef struct {
    const i2c_bus_t *i2c;
    const spi_bus_t *flash_spi;
    const delay_if_t *delay;
    void (*print)(void *ctx, const char *line); /* line has no terminator */
    void *print_ctx;
} selftest_env_t;

/* Returns the number of failed devices. */
unsigned selftest_run(const selftest_env_t *env);

#endif /* SELFTEST_H */
