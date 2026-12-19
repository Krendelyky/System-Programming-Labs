#include "sched.h"

#include <stdio.h>
#include <string.h>

#include "qpc.h" /* LR5 step 8: QF_CRIT_*, not os.h */

/* LR4: the counters are written by several tasks; the reset comes from the
 * Console AO (LR5). A reset is a few microseconds of memset, so it is done whole. */
void sched_reset_stats(sched_t *s)
{
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    for (size_t i = 0; i < s->count; i++) {
        sched_task_t *t = &s->tasks[i];
        t->runs = 0;
        t->missed = 0;
        t->jitter_max_us = 0;
        t->last_start_us = 0;
        memset(&t->time, 0, sizeof t->time);
    }
    s->window_start_us = s->micros();
    s->window_idle_us = s->idle_us != NULL ? s->idle_us() : 0U;
    s->busy_us = 0;
    s->load_pct = 0;
    s->load_max_pct = 0;
    QF_CRIT_EXIT();
}

void sched_init(sched_t *s, sched_task_t *tasks, size_t count, const sys_clock_t *clk,
                uint64_t (*micros)(void))
{
    s->tasks = tasks;
    s->count = count;
    s->clk = clk;
    s->micros = micros;
    s->cpu_us = micros;
    s->idle_us = NULL;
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

void sched_use_kernel_time(sched_t *s, uint64_t (*cpu_us)(void), uint64_t (*idle_us)(void))
{
    s->cpu_us = cpu_us;
    s->idle_us = idle_us;
    sched_reset_stats(s);
}

/* LR4: any task may close the window, so the whole step is one critical section
 * (the window start is checked again inside). */
static void close_load_window(sched_t *s, uint64_t now_us)
{
    if (now_us - s->window_start_us < SCHED_LOAD_WINDOW_US) {
        return;
    }
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    const uint64_t window = now_us - s->window_start_us;
    if (window >= SCHED_LOAD_WINDOW_US) {
        uint64_t busy = s->busy_us;
        if (s->idle_us != NULL) {
            const uint64_t idle_now = s->idle_us();
            const uint64_t idle = idle_now - s->window_idle_us;
            busy = idle < window ? window - idle : 0U;
            s->window_idle_us = idle_now;
        }
        s->load_pct = (uint32_t)(busy * 100U / window);
        s->busy_us = 0;
        if (s->load_pct > s->load_max_pct) {
            s->load_max_pct = s->load_pct;
        }
        s->window_start_us = now_us;
    }
    QF_CRIT_EXIT();
}

/* Runs t if it is due; true if it did work. */
static bool run_if_due(sched_t *s, sched_task_t *t)
{
    if (t->run == NULL) {
        return false; /* the AO that does this work counts it itself */
    }
    if (t->period_ms != 0U) {
        const uint32_t now = s->clk->now_ms(s->clk->ctx);
        if (!reached(now, t->next_ms)) {
            return false;
        }
        /* Keep the phase: the next run is a whole number of periods later.
         * Periods already gone are counted, not run in a burst. */
        const uint32_t late = (now - t->next_ms) / t->period_ms;
        t->missed += late;
        t->next_ms += (late + 1U) * t->period_ms;
    }
    note_start(t, s->micros());
    t->runs++;
    const uint64_t cpu_start = s->cpu_us();
    /* A task that only looked around is not load. */
    if (!t->run(t->ctx)) {
        return false;
    }
    const uint32_t spent = (uint32_t)(s->cpu_us() - cpu_start);
    perf_add(&t->time, spent);
    /* Several tasks add to the same sum (LR4). */
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    s->busy_us += spent;
    QF_CRIT_EXIT();
    return true;
}

bool sched_run_group(sched_t *s, uint8_t group)
{
    bool worked = false;
    for (size_t i = 0; i < s->count; i++) {
        if (s->tasks[i].group == group && run_if_due(s, &s->tasks[i])) {
            worked = true;
        }
    }
    close_load_window(s, s->micros());
    return worked;
}

void sched_run_all(sched_t *s)
{
    for (size_t i = 0; i < s->count; i++) {
        (void)run_if_due(s, &s->tasks[i]);
    }
    close_load_window(s, s->micros());
}

sched_task_t *sched_find(sched_t *s, const char *name)
{
    for (size_t i = 0; i < s->count; i++) {
        if (strcmp(s->tasks[i].name, name) == 0) {
            return &s->tasks[i];
        }
    }
    return NULL;
}

void sched_note_start(sched_t *s, sched_task_t *t, uint64_t start_us, uint32_t missed)
{
    (void)s;
    t->missed += missed;
    note_start(t, start_us);
    t->runs++;
}

void sched_note_spent(sched_t *s, sched_task_t *t, uint32_t spent_us)
{
    perf_add(&t->time, spent_us);
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    s->busy_us += spent_us;
    QF_CRIT_EXIT();
}

bool sched_set_group(sched_task_t *tasks, size_t count, const char *name, uint8_t group)
{
    for (size_t i = 0; i < count; i++) {
        if (strcmp(tasks[i].name, name) == 0) {
            tasks[i].group = group;
            return true;
        }
    }
    return false;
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
    (void)snprintf(line, sizeof line, "LOAD pct=%lu max_pct=%lu", (unsigned long)s->load_pct,
                   (unsigned long)s->load_max_pct);
    print(ctx, line);
}
