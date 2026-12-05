/*
 * Super loop scheduler (LR3): a table of tasks, each either periodic or polled on
 * every pass. Cooperative: a task runs to completion, nothing preempts it.
 */
#ifndef APP_SCHED_H
#define APP_SCHED_H

#include <stdbool.h>
#include <stddef.h>

#include "bus.h"
#include "stats.h"

/* CPU load is the share of time spent in tasks that did work, per window. */
#define SCHED_LOAD_WINDOW_US 1000000U

/* Returns true if the task did real work (false: it only checked). */
typedef bool (*sched_fn_t)(void *ctx);

typedef struct {
    const char *name;
    uint32_t period_ms; /* 0: run on every pass */
    sched_fn_t run;
    void *ctx;
    /* state, owned by the scheduler */
    uint32_t next_ms;
    uint32_t runs;
    uint32_t missed; /* periods that passed without a run */
    perf_stat_t time;        /* duration of the runs that did work */
    uint32_t jitter_max_us;  /* largest |start interval - period| */
    uint64_t last_start_us;  /* valid once runs > 0 */
} sched_task_t;

typedef struct {
    sched_task_t *tasks;
    size_t count;
    const sys_clock_t *clk;
    uint64_t (*micros)(void); /* monotonic, for the measurements only */
    perf_stat_t pass;         /* duration of a whole pass of the loop */
    uint64_t window_start_us, busy_us;
    uint32_t load_pct, load_max_pct; /* last full window and the worst one */
} sched_t;

/* All periodic tasks become due immediately. */
void sched_init(sched_t *s, sched_task_t *tasks, size_t count, const sys_clock_t *clk,
                uint64_t (*micros)(void));

/* One pass of the main loop: runs every due task once, in table order. */
void sched_pass(sched_t *s);

/* Starts the measurements anew (the schedule is not touched). */
void sched_reset_stats(sched_t *s);

/* One STAT line per task, one for the loop pass and a LOAD line. */
void sched_report(const sched_t *s, void (*print)(void *ctx, const char *line), void *ctx);

#endif /* APP_SCHED_H */
