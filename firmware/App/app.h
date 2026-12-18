/*
 * Application entry. Core/Src/main.c calls board_init(), QF_init(), app_init()
 * and aos_start() inside its USER CODE sections, then board_start_os();
 * nothing else of the product lives in main.c.
 */
#ifndef APP_APP_H
#define APP_APP_H

#include <stdbool.h>

#include "button.h"
#include "qpc.h"
#include "journal.h"
#include "sched.h"
#include "sensors.h"
#include "snapshot.h"

/* LR5: what needs no bus and no waiting: the task table and the console
 * commands. Called in main()
 * before the scheduler runs. The start-up itself runs in the AOs (the hooks
 * below and the Controller, docs/qp-design.md "Старт"). */
void app_init(void);

/* Host tests: every due task of the table in app.c runs once, in table order.
 * On the board the OS tasks run their groups themselves. */
void app_tick(void);

/* LR5: one typed line, from the Console AO (or a host test): runs it as the
 * "console" entry of the task table, so stats keep its STAT line. */
void app_console_line(const char *text, bool too_long);

/* LR5 step 8: the reply event of another AO to a command (SNAP_DONE), from the
 * Console AO; runs as the same "console" entry. */
void app_console_event(QEvt const *e);

const sensors_t *app_sensors(void);
journal_t *app_journal(void);
const snapshot_t *app_snapshot(void);
button_t *app_button(void);
/* The task table: a test runs one OS task's group with sched_run_group(). */
sched_t *app_sched(void);


/* LR5: where the AOs count their work in the rows of the task table (STAT
 * lines), and where the Controller hands its events until Journal and Camera
 * take INCIDENT themselves (docs/qp-design.md). */
#include "camera.h"
#include "controller.h"
#include "env.h"
#include "i2c_bus.h"
#include "imu.h"
#include "journal_ao.h"
const imu_meter_t *app_imu_meter(void);
const env_meter_t *app_env_meter(void);
const controller_out_t *app_controller_out(void);
const journal_meter_t *app_journal_meter(void);
const camera_meter_t *app_camera_meter(void);
snapshot_t *app_camera_snapshot(void); /* the frame buffer of the Camera */
/* The start-ups the owners of the buses run in their starting states. */
const i2c_bus_startup_t *app_i2c_startup(void);
const journal_startup_t *app_journal_startup(void);

#endif /* APP_APP_H */
