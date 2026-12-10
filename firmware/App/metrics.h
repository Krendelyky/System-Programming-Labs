/*
 * OS metrics of LR4 as console lines; the formats and their regular
 * expressions are in docs/contracts.md, section 6. Called by the console task
 * only: the work buffers are static.
 */
#ifndef APP_METRICS_H
#define APP_METRICS_H

typedef void (*metrics_print_t)(void *ctx, const char *line);

/* "TASKS n=.. t_us=..", one TASK line per task, then one STACK line per task
 * (bytes) and their sum. */
void metrics_tasks(metrics_print_t print, void *ctx);

/* "HEAP total=.. free=.. min_ever_free=..": the kernel heap, bytes. */
void metrics_heap(metrics_print_t print, void *ctx);

#endif /* APP_METRICS_H */
