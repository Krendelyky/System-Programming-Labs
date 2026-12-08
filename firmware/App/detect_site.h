/*
 * Detectors of the stationary mode (FR-06, FR-07). Pure state machines over
 * samples; the caller passes the time.
 */
#ifndef APP_DETECT_SITE_H
#define APP_DETECT_SITE_H

#include <stdbool.h>
#include <stdint.h>

#include "vec3.h"

#define VIBRATION_WINDOW_MS    1000U
#define VIBRATION_MIN_SAMPLES  10U
#define DOOR_REFERENCE_SAMPLES 4
#define DOOR_CONFIRM_SAMPLES   2U

typedef struct {
    int64_t sum[3], squares[3];
    uint32_t n, start_ms;
    bool active;
} vibration_t;

typedef struct {
    vec3_t reference; /* field with the door closed, as armed */
    int32_t taken;    /* samples averaged into the reference so far */
    uint32_t over;    /* consecutive samples away from it */
    bool open;
} door_t;

/*
 * FR-06. RMS of the acceleration around its mean (gravity removed) over windows
 * of one second. True once when a window exceeds limit_mg; the next event needs
 * a window below 80 % of it.
 */
bool vibration_feed(vibration_t *v, const vec3_t *accel_mg, int32_t limit_mg, uint32_t now_ms,
                    int32_t *rms_mg);

/*
 * FR-07. The first samples after a reset give the reference field. True once
 * when the field stays more than limit_mgauss away from it; the door counts as
 * closed again below half the limit.
 */
bool door_feed(door_t *d, const vec3_t *mag_mgauss, int32_t limit_mgauss, int32_t *change_mgauss);

#endif /* APP_DETECT_SITE_H */
