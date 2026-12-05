#include "detect_env.h"

#include <math.h>

#define SEA_LEVEL_PA    101325.0f
#define HEIGHT_SCALE_DM 443300.0f
#define HEIGHT_EXPONENT 0.1902949f

int32_t altitude_dm(int32_t pressure_pa)
{
    const float ratio = (float)pressure_pa / SEA_LEVEL_PA;
    return (int32_t)lroundf(HEIGHT_SCALE_DM * (1.0f - powf(ratio, HEIGHT_EXPONENT)));
}

static void drop_oldest(altitude_t *a)
{
    a->head = (a->head + 1U) % ALTITUDE_WINDOW_SAMPLES;
    a->count--;
}

static void append(altitude_t *a, int32_t height, uint32_t now_ms)
{
    if (a->count == ALTITUDE_WINDOW_SAMPLES) {
        drop_oldest(a);
    }
    const size_t i = (a->head + a->count) % ALTITUDE_WINDOW_SAMPLES;
    a->height_dm[i] = height;
    a->t_ms[i] = now_ms;
    a->count++;
}

bool altitude_feed(altitude_t *a, int32_t pressure_pa, int32_t limit_dm, uint32_t now_ms,
                   int32_t *change_dm)
{
    const int32_t height = altitude_dm(pressure_pa);
    while (a->count > 0U && now_ms - a->t_ms[a->head] > ALTITUDE_WINDOW_MS) {
        drop_oldest(a);
    }
    int32_t change = 0;
    for (size_t i = 0; i < a->count; i++) {
        const int32_t d = height - a->height_dm[(a->head + i) % ALTITUDE_WINDOW_SAMPLES];
        if ((d < 0 ? -d : d) > (change < 0 ? -change : change)) {
            change = d;
        }
    }
    const bool event = change > limit_dm || change < -limit_dm;
    if (event) {
        a->head = 0;
        a->count = 0;
        *change_dm = change;
    }
    append(a, height, now_ms);
    return event;
}

bool corridor_feed(corridor_t *c, int32_t value, int32_t min, int32_t max, uint32_t hold_ms,
                   uint32_t now_ms)
{
    if (value >= min && value <= max) {
        c->outside = false;
        c->reported = false;
        return false;
    }
    if (!c->outside) {
        c->outside = true;
        c->since_ms = now_ms;
        return false;
    }
    if (c->reported || now_ms - c->since_ms <= hold_ms) {
        return false;
    }
    c->reported = true;
    return true;
}
