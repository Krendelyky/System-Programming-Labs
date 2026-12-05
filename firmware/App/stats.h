/*
 * Timing statistics (LR3 section 5.1). Durations in microseconds; the STAT line
 * format is the one of the lab manual, with extra keys at the end.
 */
#ifndef APP_STATS_H
#define APP_STATS_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t count, min_us, max_us;
    uint64_t sum_us;
} perf_stat_t;

void perf_add(perf_stat_t *s, uint32_t us);

uint32_t perf_avg_us(const perf_stat_t *s);

/* "STAT name=<name> n=.. min_us=.. avg_us=.. max_us=.." into buf. */
void perf_format(char *buf, size_t size, const char *name, const perf_stat_t *s);

#endif /* APP_STATS_H */
