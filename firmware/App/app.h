/*
 * Application entry. Core/Src/main.c calls board_init() and then app_run()
 * inside its USER CODE sections; nothing else of the product lives in main.c.
 */
#ifndef APP_APP_H
#define APP_APP_H

#include <stdbool.h>

#include "button.h"
#include "journal.h"
#include "sched.h"
#include "sensors.h"
#include "snapshot.h"

/* Boot sequence: banner, camera reset, I2C scan, self-test, sensors, console prompt.
 * LR4: creates the OS tasks and lets them run once everything is set up. */
void app_start(void);

/* Host tests: every due task of the table in app.c runs once, in table order.
 * On the board the OS tasks run their groups themselves. */
void app_tick(void);

/* LR5: one typed line, from the Console AO (or a host test): runs it as the
 * "console" entry of the task table, so stats keep its STAT line. */
void app_console_line(const char *text, bool too_long);

const sensors_t *app_sensors(void);
journal_t *app_journal(void);
const snapshot_t *app_snapshot(void);
button_t *app_button(void);
/* The task table: a test runs one OS task's group with sched_run_group(). */
sched_t *app_sched(void);

/* The body of the start task (board_start_os): app_start(), then it returns and
 * the start task ends; the OS tasks run the product from then on (LR4, 3.15). */
void app_run(void);

/* LR5: where the AOs count their work in the rows of the task table (STAT
 * lines), and where the Controller hands its events until Journal and Camera
 * take INCIDENT themselves (docs/qp-design.md). */
#include "controller.h"
#include "env.h"
#include "imu.h"
#include "journal_ao.h"
const imu_meter_t *app_imu_meter(void);
const env_meter_t *app_env_meter(void);
const controller_out_t *app_controller_out(void);
const journal_meter_t *app_journal_meter(void);

#endif /* APP_APP_H */
