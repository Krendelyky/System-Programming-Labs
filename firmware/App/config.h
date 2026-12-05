/*
 * Product settings (PRD): mode, arming and the thresholds of the detectors.
 * Defaults are the PRD values; the CLI changes them at run time (FR-11).
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { MODE_CARGO = 0, MODE_SITE } product_mode_t;

typedef struct {
    product_mode_t mode;
    bool armed;
    int32_t shock_mg;     /* FR-01: |a| above this is a shock           */
    int32_t tilt_deg;     /* FR-02: deviation from the armed pose ...   */
    int32_t tilt_ms;      /* ... lasting longer than this               */
    int32_t rotation_dps; /* FR-03: |angular rate| above this           */
} config_t;

static inline config_t config_default(void)
{
    return (config_t){
        .mode = MODE_CARGO,
        .armed = true,
        .shock_mg = 3000,
        .tilt_deg = 60,
        .tilt_ms = 1000,
        .rotation_dps = 300,
    };
}

#endif /* APP_CONFIG_H */
