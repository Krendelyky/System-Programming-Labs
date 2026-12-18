/*
 * Task table with timing statistics. LR3 ran it as a super loop; LR4
 * runs each group of entries from its own OS task (sched_run_group), so the
 * STAT lines keep their meaning. An entry is either periodic or runs every time
 * its group runs. Within a group the entries run to completion, in table order.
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
    sched_fn_t run;     /* LR5: NULL for a row that only carries the measurements of an AO */
    void *ctx;
    uint8_t group; /* the OS task that runs it (app.c); 0 on the board: nobody */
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
    /* LR4, see sched_use_kernel_time(); by default micros and NULL. */
    uint64_t (*cpu_us)(void);  /* CPU time of the calling task */
    uint64_t (*idle_us)(void); /* CPU time of the idle task; NULL: LOAD = busy_us */
    uint64_t window_start_us, busy_us, window_idle_us;
    uint32_t load_pct, load_max_pct; /* last full window and the worst one */
} sched_t;

/* All periodic tasks become due immediately. */
void sched_init(sched_t *s, sched_task_t *tasks, size_t count, const sys_clock_t *clk,
                uint64_t (*micros)(void));

/* Runs every due task of one group once, in table order (called by the OS task
 * of that group), and closes the LOAD window when it is over. True if any of
 * them did work. */
bool sched_run_group(sched_t *s, uint8_t group);

/* Host tests: every due task of the table once, in table order, whatever its
 * group (on the board the OS tasks do that between them). */
void sched_run_all(sched_t *s);

/*
 * LR4: under preemption the wall time of a run includes the tasks that
 * preempted it, and LOAD as a sum of such times goes past 100 %. With the kernel
 * run-time stats a run costs the CPU time of the task that ran it (cpu_us), and
 * LOAD is the share of the window the idle task did not get (idle_us). Starts
 * the measurements anew.
 */
void sched_use_kernel_time(sched_t *s, uint64_t (*cpu_us)(void), uint64_t (*idle_us)(void));

/* Puts the entry called name into group; false if there is none. Call before the
 * tasks start. */
bool sched_set_group(sched_task_t *tasks, size_t count, const char *name, uint8_t group);

/* LR5: an active object runs the work of an entry itself (no group); these
 * record it as sched_run_group would. The entry called name, NULL if none. */
sched_task_t *sched_find(sched_t *s, const char *name);
/* A period of t started at start_us; missed periods gone since the last one. */
void sched_note_start(sched_t *s, sched_task_t *t, uint64_t start_us, uint32_t missed);
/* A run of t did work and took spent_us. */
void sched_note_spent(sched_t *s, sched_task_t *t, uint32_t spent_us);

/* Starts the measurements anew (the schedule is not touched). */
void sched_reset_stats(sched_t *s);

/* One STAT line per task and a LOAD line. */
void sched_report(const sched_t *s, void (*print)(void *ctx, const char *line), void *ctx);

#endif /* APP_SCHED_H */
