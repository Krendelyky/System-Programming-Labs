#include "detect_site.h"

#include <math.h>
#include <string.h>

#include "detect_motion.h"

static void window_add(vibration_t *v, const vec3_t *a)
{
    const int32_t axes[3] = { a->x, a->y, a->z };
    for (int i = 0; i < 3; i++) {
        v->sum[i] += axes[i];
        v->squares[i] += (int64_t)axes[i] * axes[i];
    }
    v->n++;
}

static int32_t window_rms(const vibration_t *v)
{
    float variance = 0.0f;
    for (int i = 0; i < 3; i++) {
        /* n * sum(x^2) - sum(x)^2 is exact in integers. */
        const int64_t d = (int64_t)v->n * v->squares[i] - v->sum[i] * v->sum[i];
        variance += (float)d / ((float)v->n * (float)v->n);
    }
    return (int32_t)(sqrtf(variance) + 0.5f);
}

static void window_start(vibration_t *v, uint32_t now_ms)
{
    memset(v->sum, 0, sizeof v->sum);
    memset(v->squares, 0, sizeof v->squares);
    v->n = 0;
    v->start_ms = now_ms;
}

bool vibration_feed(vibration_t *v, const vec3_t *accel_mg, int32_t limit_mg, uint32_t now_ms,
                    int32_t *rms_mg)
{
    if (v->n == 0U) {
        window_start(v, now_ms);
    }
    window_add(v, accel_mg);
    if (now_ms - v->start_ms < VIBRATION_WINDOW_MS) {
        return false;
    }
    bool event = false;
    /* Too few samples (the loop was busy) say nothing about the RMS. */
    if (v->n >= VIBRATION_MIN_SAMPLES) {
        const int32_t rms = window_rms(v);
        if (rms > limit_mg) {
            event = !v->active;
            v->active = true;
            *rms_mg = rms;
        } else if (rms < limit_mg - limit_mg / 5) {
            v->active = false;
        }
    }
    v->n = 0;
    return event;
}

/* Running mean of the first samples. */
static void learn_reference(door_t *d, const vec3_t *m)
{
    d->taken++;
    d->reference.x += (m->x - d->reference.x) / d->taken;
    d->reference.y += (m->y - d->reference.y) / d->taken;
    d->reference.z += (m->z - d->reference.z) / d->taken;
}

bool door_feed(door_t *d, const vec3_t *mag_mgauss, int32_t limit_mgauss, int32_t *change_mgauss)
{
    if (d->taken < DOOR_REFERENCE_SAMPLES) {
        learn_reference(d, mag_mgauss);
        return false;
    }
    const vec3_t delta = { mag_mgauss->x - d->reference.x, mag_mgauss->y - d->reference.y,
                           mag_mgauss->z - d->reference.z };
    const int32_t change = (int32_t)vec3_norm(&delta);
    if (change <= limit_mgauss) {
        d->over = 0;
        if (change < limit_mgauss / 2) {
            d->open = false;
        }
        return false;
    }
    d->over++;
    if (d->open || d->over < DOOR_CONFIRM_SAMPLES) {
        return false;
    }
    d->open = true;
    *change_mgauss = change;
    return true;
}
