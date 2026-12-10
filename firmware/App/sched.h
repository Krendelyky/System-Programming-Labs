/*
 * Super loop scheduler (LR3): a table of tasks, each either periodic or polled on
 * every pass. Cooperative: a task runs to completion, nothing preempts it.
 *
 * LR4: an entry may belong to a group other than 0. Such entries are run by an
 * OS task (sched_run_group) instead of the loop pass, with the same timing
 * statistics, so the STAT lines keep their meaning while the loop shrinks.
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
    uint8_t group; /* 0: the super loop; else the OS task that runs it (LR4) */
    /* state, owned by the scheduler */
    uint32_t next_ms;
    uint32_t runs;
    uint32_t missed; /* periods that passed without a run */
    perf_stat_t time;        /* CPU time of the runs that did work */
    uint32_t jitter_max_us;  /* largest |start interval - period| */
    uint64_t last_start_us;  /* valid once runs > 0 */
} sched_task_t;

typedef struct {
    sched_task_t *tasks;
    size_t count;
    const sys_clock_t *clk;
    uint64_t (*micros)(void); /* monotonic, for the measurements only */
    /* LR4 (3.14), see sched_use_kernel_time(); by default micros and NULL. */
    uint64_t (*cpu_us)(void);  /* CPU time of the calling task */
    uint64_t (*idle_us)(void); /* CPU time of the idle task; NULL: LOAD = busy_us */
    perf_stat_t pass;          /* duration of a whole pass of the loop */
    uint64_t window_start_us, busy_us, window_idle_us;
    uint32_t load_pct, load_max_pct; /* last full window and the worst one */
} sched_t;

/* All periodic tasks become due immediately. */
void sched_init(sched_t *s, sched_task_t *tasks, size_t count, const sys_clock_t *clk,
                uint64_t (*micros)(void));

/* One pass of the main loop: runs every due task of group 0 once, in table order. */
void sched_pass(sched_t *s);

/* LR4: runs every due task of one group once, in table order (called by the OS
 * task of that group). True if any of them did work. */
bool sched_run_group(sched_t *s, uint8_t group);

/* Host tests: sched_run_group() for every group but 0, in table order. */
void sched_run_groups(sched_t *s);

/*
 * LR4 (3.14): under preemption the wall time of a run includes the tasks that
 * preempted it, and LOAD as a sum of such times goes past 100 %. With the kernel
 * run-time stats a run costs the CPU time of the task that ran it (cpu_us), and
 * LOAD is the share of the window the idle task did not get (idle_us). Starts
 * the measurements anew.
 */
void sched_use_kernel_time(sched_t *s, uint64_t (*cpu_us)(void), uint64_t (*idle_us)(void));

/* Puts the entry called name into group; false if there is none. Call before the
 * tasks start. */
bool sched_set_group(sched_task_t *tasks, size_t count, const char *name, uint8_t group);

/* Starts the measurements anew (the schedule is not touched). */
void sched_reset_stats(sched_t *s);

/* One STAT line per task, one for the loop pass and a LOAD line. */
void sched_report(const sched_t *s, void (*print)(void *ctx, const char *line), void *ctx);

#endif /* APP_SCHED_H */
