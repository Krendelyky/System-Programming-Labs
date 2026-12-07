#include "detect_light.h"

bool light_feed(light_t *l, uint32_t darkness, int32_t limit_pct, int32_t *ratio_pct)
{
    if (l->taken < LIGHT_REFERENCE_SAMPLES) {
        l->sum += darkness;
        l->taken++;
        if (l->taken == LIGHT_REFERENCE_SAMPLES) {
            l->reference = (uint32_t)(l->sum / LIGHT_REFERENCE_SAMPLES);
        }
        return false;
    }
    const uint64_t ratio = (uint64_t)l->reference * 100U / (darkness != 0U ? darkness : 1U);
    const int32_t r = ratio > (uint64_t)INT32_MAX ? INT32_MAX : (int32_t)ratio;
    if (l->lit) {
        if ((int64_t)r * 4 < (int64_t)limit_pct * 3) {
            l->lit = false; /* back near the reference: the next switch-on counts */
        }
        return false;
    }
    if (r < limit_pct) {
        l->over = 0;
        return false;
    }
    if (++l->over < LIGHT_CONFIRM_SAMPLES) {
        return false;
    }
    l->over = 0;
    l->lit = true;
    *ratio_pct = r;
    return true;
}
