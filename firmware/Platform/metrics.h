/*
 * OS metrics of LR4 as console lines; the formats and their regular
 * expressions are in docs/contracts.md, section 6. Called by the Console AO
 * only (LR5): the work buffers are static.
 *
 * LR5 step 8: in Platform/, beside os.h, so App/ needs no kernel API; App/
 * includes only this header (no FreeRTOS, no HAL).
 */
#ifndef PLATFORM_METRICS_H
#define PLATFORM_METRICS_H

typedef void (*metrics_print_t)(void *ctx, const char *line);

/* "TASKS n=.. t_us=..", one TASK line per task, then one STACK line per task
 * (bytes) and their sum. */
void metrics_tasks(metrics_print_t print, void *ctx);

/* "HEAP total=.. free=.. min_ever_free=..": the kernel heap, bytes. */
void metrics_heap(metrics_print_t print, void *ctx);

/*
 * Records the next OS_TRACE_LENGTH context switches (at most 1 s) and prints
 * "TRACE n=.. span_us=.. switches=.." with one "TRACE t_us=.. task=.." line per
 * switch, t_us from the first one.
 */
void metrics_trace(metrics_print_t print, void *ctx);

/*
 * "TICK n=.. min_cycles=.. avg_cycles=.. max_cycles=.. avg_ns=.. max_ns=..
 * cpu_ppm=..": the tick interrupt measured for 1 s; cpu_ppm is its share of
 * the core in millionths.
 */
void metrics_tick_cost(metrics_print_t print, void *ctx);

/* DBG_MARKER as the product shares it (App/marker.h): swcost draws its pulses
 * inside the hold of the console command without cutting the hold of another
 * user. */
typedef struct {
    void (*drop)(void);
    void (*raise)(void);
} metrics_marker_t;

/* Creates the task metrics_switch_cost() wakes. Once, at start. marker must
 * stay valid. */
void metrics_start(const metrics_marker_t *marker);

/*
 * "SWITCH n=.. min_cycles=.. avg_cycles=.. max_cycles=.. min_ns=.. avg_ns=..
 * max_ns=..": from os_notify() to the first instruction of a task of higher
 * priority, 100 times. DBG_MARKER is high for exactly that interval, so the
 * analyzer sees the same pulses. Max includes whatever preempted the pair.
 */
void metrics_switch_cost(metrics_print_t print, void *ctx);

/* What the woken task does; public for the host tests, which run no tasks. */
void metrics_probe_woken(void);

#endif /* PLATFORM_METRICS_H */
