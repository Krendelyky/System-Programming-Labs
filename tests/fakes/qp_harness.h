/*
 * Runs active objects on the host (LR5) without threads: the tests start the
 * AOs, post or tick, and qp_harness_run() dispatches every queued event, the
 * AO of the highest priority first, one RTC step at a time, as the kernel
 * would. Built on the POSIX-QV port of QP/C.
 */
#ifndef QP_HARNESS_H
#define QP_HARNESS_H

#include <stddef.h>

#include "qpc.h"

/* Fresh time events and no AO registered. Pools are set up on the first call
 * only (QP cannot remove a pool); call from setUp(). */
void qp_harness_reset(void);

/* Starts ao at prio with a queue of len events (static storage inside). */
void qp_harness_start(QActive *ao, uint8_t prio, size_t len);

/* Dispatches queued events until every queue is empty; returns how many. */
size_t qp_harness_run(void);

/* n kernel ticks: the fake clock moves 1 ms, the time events count, and the
 * queued events run after each tick. */
void qp_harness_tick(unsigned n);

#endif /* QP_HARNESS_H */
