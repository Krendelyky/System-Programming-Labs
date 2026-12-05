#include "stats.h"

#include <stdio.h>

void perf_add(perf_stat_t *s, uint32_t us)
{
    if (s->count == 0U || us < s->min_us) {
        s->min_us = us;
    }
    if (us > s->max_us) {
        s->max_us = us;
    }
    s->sum_us += us;
    s->count++;
}

uint32_t perf_avg_us(const perf_stat_t *s)
{
    return s->count == 0U ? 0U : (uint32_t)(s->sum_us / s->count);
}

void perf_format(char *buf, size_t size, const char *name, const perf_stat_t *s)
{
    (void)snprintf(buf, size, "STAT name=%s n=%lu min_us=%lu avg_us=%lu max_us=%lu", name,
                   (unsigned long)s->count, (unsigned long)s->min_us,
                   (unsigned long)perf_avg_us(s), (unsigned long)s->max_us);
}
