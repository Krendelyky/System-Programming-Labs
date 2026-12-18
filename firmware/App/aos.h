/*
 * Start of the active objects (LR5): event pools, the subscriber table, then
 * every AO with its priority, queue and stack. All memory is static.
 */
#ifndef APP_AOS_H
#define APP_AOS_H

/** QP priorities of the AOs (1..QF_MAX_ACTIVE, unique, larger runs first).
 *  The port uses the same number as the FreeRTOS task priority. */
#define HEARTBEAT_PRIO 1U
#define CONSOLE_PRIO   3U

/** Call after QF_init() and before QF_run(). */
void aos_start(void);

#endif /* APP_AOS_H */
