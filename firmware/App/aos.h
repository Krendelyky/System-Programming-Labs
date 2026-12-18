/*
 * Start of the active objects (LR5): event pools, the subscriber table, then
 * every AO with its priority, queue and stack. All memory is static.
 */
#ifndef APP_AOS_H
#define APP_AOS_H

/** QP priorities of the AOs (1..QF_MAX_ACTIVE, unique, larger runs first).
 *  The port uses the same number as the FreeRTOS task priority. The owner of a
 *  resource runs above all its clients (docs/qp-design.md). */
#define I2C_BUS_PRIO   9U
#define IMU_PRIO       8U
#define JOURNAL_PRIO   7U
#define CONTROLLER_PRIO 6U
#define ENV_PRIO       5U
#define HEARTBEAT_PRIO 1U
#define CONSOLE_PRIO   3U

/** Call after QF_init() and before QF_run(). */
void aos_start(void);

/** LR5, until the start-up moves into the AOs (step 6): the start-up of LR4
 *  (self-test, sensors_init) is over, Imu and Env may use the buses. Called from
 *  the start-up task once app_run() returns. (The Controller is told by
 *  app_start() itself: controller_start().) */
void aos_go(void);

#endif /* APP_AOS_H */
