/*
 * Motion detectors (FR-01..FR-03). Pure state machines over samples: no bus, no
 * clock, the caller passes the time.
 */
#ifndef APP_DETECT_MOTION_H
#define APP_DETECT_MOTION_H

#include <stdbool.h>

#include "vec3.h"

/* A peak is reported when the value falls back, or at the latest after this
 * long: a snapshot has to start within 500 ms of the incident (FR-09). */
#define PEAK_REPORT_MS 50U

/* An excursion that starts sooner than this after the previous one ended is
 * part of the same incident: a hand turning the board crosses the threshold
 * several times a second (6 rotation events in 2 s on the stand). */
#define PEAK_QUIET_MS 1000U

typedef struct {
    bool active, reported;
    int32_t peak;
    uint32_t since_ms;
    bool ended; /* an excursion has ended at ended_ms */
    uint32_t ended_ms;
} peak_t;

typedef struct {
    vec3_t reference; /* acceleration in the armed pose */
    bool has_reference, beyond, reported;
    uint32_t since_ms;
} tilt_t;

/* Length of a vector, rounded down. */
uint32_t vec3_norm(const vec3_t *v);

/*
 * One event per excursion above threshold; *peak is the largest value seen by
 * then. The excursion ends below 80 % of the threshold (hysteresis); one that
 * starts within PEAK_QUIET_MS of the previous end gives no event.
 */
bool peak_feed(peak_t *p, int32_t value, int32_t threshold, uint32_t now_ms, int32_t *peak);

/*
 * FR-02. The first still sample after a reset becomes the reference. True once
 * when the angle to it stays above limit_deg for longer than hold_ms; the next
 * event needs a return below limit_deg - 5. Samples far from 1 g are ignored:
 * during a shock the vector does not show the orientation.
 */
bool tilt_feed(tilt_t *t, const vec3_t *accel_mg, int32_t limit_deg, uint32_t hold_ms,
               uint32_t now_ms, int32_t *angle_deg);

#endif /* APP_DETECT_MOTION_H */
