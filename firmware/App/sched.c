#include "sched.h"

#include <stdio.h>
#include <string.h>

void sched_reset_stats(sched_t *s)
{
    for (size_t i = 0; i < s->count; i++) {
        sched_task_t *t = &s->tasks[i];
        t->runs = 0;
        t->missed = 0;
        t->jitter_max_us = 0;
        t->last_start_us = 0;
        memset(&t->time, 0, sizeof t->time);
    }
    memset(&s->pass, 0, sizeof s->pass);
    s->window_start_us = s->micros();
    s->busy_us = 0;
    s->load_pct = 0;
    s->load_max_pct = 0;
}

void sched_init(sched_t *s, sched_task_t *tasks, size_t count, const sys_clock_t *clk,
                uint64_t (*micros)(void))
{
    s->tasks = tasks;
    s->count = count;
    s->clk = clk;
    s->micros = micros;
    const uint32_t now = clk->now_ms(clk->ctx);
    for (size_t i = 0; i < count; i++) {
        tasks[i].next_ms = now;
    }
    sched_reset_stats(s);
}

/* Wrap-safe "now is at or after t" for a 32-bit millisecond clock. */
static bool reached(uint32_t now, uint32_t t)
{
    return (int32_t)(now - t) >= 0;
}

static void note_start(sched_task_t *t, uint64_t start_us)
{
    if (t->period_ms != 0U && t->runs != 0U) {
        const int64_t error = (int64_t)(start_us - t->last_start_us) -
                              (int64_t)t->period_ms * 1000;
        const uint32_t jitter = (uint32_t)(error < 0 ? -error : error);
        if (jitter > t->jitter_max_us) {
            t->jitter_max_us = jitter;
        }
    }
    t->last_start_us = start_us;
}

static void close_load_window(sched_t *s, uint64_t now_us)
{
    const uint64_t window = now_us - s->window_start_us;
    if (window < SCHED_LOAD_WINDOW_US) {
        return;
    }
    s->load_pct = (uint32_t)(s->busy_us * 100U / window);
    if (s->load_pct > s->load_max_pct) {
        s->load_max_pct = s->load_pct;
    }
    s->busy_us = 0;
    s->window_start_us = now_us;
}

void sched_pass(sched_t *s)
{
    const uint64_t pass_start = s->micros();
    for (size_t i = 0; i < s->count; i++) {
        sched_task_t *t = &s->tasks[i];
        if (t->period_ms != 0U) {
            const uint32_t now = s->clk->now_ms(s->clk->ctx);
            if (!reached(now, t->next_ms)) {
                continue;
            }
            /* Keep the phase: the next run is a whole number of periods later.
             * Periods already gone are counted, not run in a burst. */
            const uint32_t late = (now - t->next_ms) / t->period_ms;
            t->missed += late;
            t->next_ms += (late + 1U) * t->period_ms;
        }
        const uint64_t start = s->micros();
        note_start(t, start);
        t->runs++;
        /* A task that only looked around is not load. */
        if (t->run(t->ctx)) {
            const uint32_t spent = (uint32_t)(s->micros() - start);
            perf_add(&t->time, spent);
            s->busy_us += spent;
        }
    }
    const uint64_t end = s->micros();
    perf_add(&s->pass, (uint32_t)(end - pass_start));
    close_load_window(s, end);
}

void sched_report(const sched_t *s, void (*print)(void *ctx, const char *line), void *ctx)
{
    char line[160];
    for (size_t i = 0; i < s->count; i++) {
        const sched_task_t *t = &s->tasks[i];
        perf_format(line, sizeof line, t->name, &t->time);
        const size_t used = strlen(line);
        (void)snprintf(&line[used], sizeof line - used, " period_ms=%lu jit_max_us=%lu missed=%lu",
                       (unsigned long)t->period_ms, (unsigned long)t->jitter_max_us,
                       (unsigned long)t->missed);
        print(ctx, line);
    }
    perf_format(line, sizeof line, "loop", &s->pass);
    print(ctx, line);
    (void)snprintf(line, sizeof line, "LOAD pct=%lu max_pct=%lu", (unsigned long)s->load_pct,
                   (unsigned long)s->load_max_pct);
    print(ctx, line);
}
