/*
 * Super loop scheduler (LR3): a table of tasks, each either periodic or polled on
 * every pass. Cooperative: a task runs to completion, nothing preempts it.
 */
#ifndef APP_SCHED_H
#define APP_SCHED_H

#include <stdbool.h>
#include <stddef.h>

#include "bus.h"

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
} sched_task_t;

typedef struct {
    sched_task_t *tasks;
    size_t count;
    const sys_clock_t *clk;
} sched_t;

/* All periodic tasks become due immediately. */
void sched_init(sched_t *s, sched_task_t *tasks, size_t count, const sys_clock_t *clk);

/* One pass of the main loop: runs every due task once, in table order. */
void sched_pass(sched_t *s);

#endif /* APP_SCHED_H */
