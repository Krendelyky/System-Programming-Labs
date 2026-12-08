/*
 * Environment detectors (FR-04, FR-05). Pure state machines over barometer
 * samples; the caller passes the time.
 */
#ifndef APP_DETECT_ENV_H
#define APP_DETECT_ENV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ALTITUDE_WINDOW_MS      60000U
#define ALTITUDE_WINDOW_SAMPLES 64U /* one sample per second, with a margin */

typedef struct {
    int32_t height_dm[ALTITUDE_WINDOW_SAMPLES];
    uint32_t t_ms[ALTITUDE_WINDOW_SAMPLES];
    size_t head, count;
} altitude_t;

typedef struct {
    bool outside, reported;
    uint32_t since_ms;
} corridor_t;

/* Height above the 1013.25 hPa level (international barometric formula). */
int32_t altitude_dm(int32_t pressure_pa);

/*
 * FR-04. True when the new height differs by more than limit_dm from any sample
 * of the last 60 s; *change_dm is signed (positive: went up). The window then
 * starts anew, so one climb gives one event per limit_dm.
 */
bool altitude_feed(altitude_t *a, int32_t pressure_pa, int32_t limit_dm, uint32_t now_ms,
                   int32_t *change_dm);

/*
 * FR-05. True once when value stays outside [min, max] for longer than hold_ms;
 * the next event needs a return inside.
 */
bool corridor_feed(corridor_t *c, int32_t value, int32_t min, int32_t max, uint32_t hold_ms,
                   uint32_t now_ms);

#endif /* APP_DETECT_ENV_H */
