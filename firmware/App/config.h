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
    int32_t altitude_dm;  /* FR-04: height change within 60 s           */
    int32_t temp_min_dc;  /* FR-05: temperature corridor, 0.1 degC ...  */
    int32_t temp_max_dc;
    int32_t temp_ms;      /* ... left for longer than this              */
    int32_t vibration_mg; /* FR-06: RMS over one second                 */
    int32_t door_mgauss;  /* FR-07: change of the magnetic field        */
    int32_t light_pct;    /* FR-08: brightness vs armed, percent        */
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
        .altitude_dm = 50,
        .temp_min_dc = 20,
        .temp_max_dc = 80,
        .temp_ms = 60000,
        .vibration_mg = 100, /* starting values: tune on the stand */
        .door_mgauss = 150,
        .light_pct = 200,    /* x2: room light x2.5..x4, dark noise x1.5 */
    };
}

#endif /* APP_CONFIG_H */
