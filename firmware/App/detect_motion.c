#include "detect_motion.h"

#include <math.h>

#define STILL_MIN_MG   500U
#define STILL_MAX_MG   1500U
#define TILT_BACK_DEG  5
#define DEG_PER_RADIAN 57.2957795f

uint32_t vec3_norm(const vec3_t *v)
{
    const float x = (float)v->x, y = (float)v->y, z = (float)v->z;
    return (uint32_t)sqrtf(x * x + y * y + z * z);
}

bool peak_feed(peak_t *p, int32_t value, int32_t threshold, uint32_t now_ms, int32_t *peak)
{
    if (!p->active) {
        if (value <= threshold) {
            return false;
        }
        /* Soon after the last excursion this is the same incident: no new event. */
        const bool same = p->ended && now_ms - p->ended_ms < PEAK_QUIET_MS;
        *p = (peak_t){ .active = true, .reported = same, .peak = value, .since_ms = now_ms,
                       .ended = p->ended, .ended_ms = p->ended_ms };
        return false;
    }
    if (value > p->peak) {
        p->peak = value;
    }
    const bool over = value < threshold - threshold / 5;
    bool report = false;
    if (!p->reported && (over || now_ms - p->since_ms >= PEAK_REPORT_MS)) {
        p->reported = true;
        *peak = p->peak;
        report = true;
    }
    if (over) {
        p->active = false;
        p->ended = true;
        p->ended_ms = now_ms;
    }
    return report;
}

static int32_t angle_between_deg(const vec3_t *a, const vec3_t *b)
{
    const float dot = (float)a->x * (float)b->x + (float)a->y * (float)b->y +
                      (float)a->z * (float)b->z;
    float c = dot / ((float)vec3_norm(a) * (float)vec3_norm(b));
    c = c > 1.0f ? 1.0f : (c < -1.0f ? -1.0f : c);
    return (int32_t)(acosf(c) * DEG_PER_RADIAN + 0.5f);
}

bool tilt_feed(tilt_t *t, const vec3_t *accel_mg, int32_t limit_deg, uint32_t hold_ms,
               uint32_t now_ms, int32_t *angle_deg)
{
    const uint32_t norm = vec3_norm(accel_mg);
    if (norm < STILL_MIN_MG || norm > STILL_MAX_MG) {
        return false;
    }
    if (!t->has_reference) {
        t->reference = *accel_mg;
        t->has_reference = true;
        return false;
    }
    const int32_t angle = angle_between_deg(&t->reference, accel_mg);
    if (angle <= limit_deg) {
        if (angle < limit_deg - TILT_BACK_DEG) {
            t->beyond = false;
            t->reported = false;
        } else if (!t->reported) {
            t->beyond = false; /* back under the limit before the hold time */
        }
        return false;
    }
    if (!t->beyond) {
        t->beyond = true;
        t->since_ms = now_ms;
        return false;
    }
    if (t->reported || now_ms - t->since_ms <= hold_ms) {
        return false;
    }
    t->reported = true;
    *angle_deg = angle;
    return true;
}
