/*
 * Application entry. Core/Src/main.c calls board_init() and then app_run()
 * inside its USER CODE sections; nothing else of the product lives in main.c.
 */
#ifndef APP_APP_H
#define APP_APP_H

#include "button.h"
#include "events.h"
#include "journal.h"
#include "sensors.h"
#include "snapshot.h"

/* Boot sequence: banner, camera reset, I2C scan, self-test, sensors, console prompt. */
void app_start(void);

/* One pass of the main loop: every due task of the table in app.c runs once. */
void app_tick(void);

/* The event queue of the running application (valid after app_start()). */
events_t *app_events(void);
const sensors_t *app_sensors(void);
journal_t *app_journal(void);
const snapshot_t *app_snapshot(void);
const button_t *app_button(void);

/* app_start(), then app_tick() forever. Never returns. */
void app_run(void);

#endif /* APP_APP_H */
