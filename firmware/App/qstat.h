/*
 * QSTAT (LR5 step 9): how full the AO queues, the event pools and the defer
 * queues have been since the start, to size them (docs/qp-design.md, "Пул",
 * "Що вимірюємо інакше, ніж у ЛР4"). aos.c registers what it starts; the
 * qstat console command prints one line per entry:
 *
 *   QSTAT kind=<queue|pool|defer> name=<name> len=<entries> max_used=<n> min_free=<n>
 *
 * queue: the deepest fill of the AO queue (board_ao_queue_max_used());
 * pool:  QF_getPoolMin() of a QF pool, numbered from 1 as QF_poolInit() got them;
 * defer: the nMin of a QEQueue the AO defers events into.
 */
#ifndef APP_QSTAT_H
#define APP_QSTAT_H

#include <stdint.h>

#include "qpc.h"

#define QSTAT_MAX_ROWS 16U

typedef void (*qstat_print_t)(void *ctx, const char *line);

/* Forgets every entry (host tests). */
void qstat_reset(void);

/* ao: started, with a queue of len events. */
void qstat_add_queue(const char *name, QActive const *ao, uint16_t len);

/* num: the QF pool number, from 1; blocks: its length. */
void qstat_add_pool(const char *name, uint8_t num, uint16_t blocks);

/* q: initialised by QEQueue_init(); it stays valid. */
void qstat_add_defer(const char *name, QEQueue const *q);

/* One QSTAT line per entry, in the order they were added. */
void qstat_print(qstat_print_t print, void *ctx);

#endif /* APP_QSTAT_H */
