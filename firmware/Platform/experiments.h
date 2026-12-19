/*
 * OS scenarios of LR4: each one is a separate firmware build,
 * `make build EXP=<name>`, so the product firmware never carries them. The list
 * and the expected results are in docs/rtos-design.md, "Експерименти".
 *
 * Output: one line per measurement, "EXP,<name>,<key>=<value>,...". The run log
 * (tools/run_log.py) keeps them next to the STAT and COUNT lines.
 */
#ifndef PLATFORM_EXPERIMENTS_H
#define PLATFORM_EXPERIMENTS_H

#include <stdbool.h>
#include <stdint.h>

/* The experiment tasks start this long after the boot: the product is up and
 * the run logger has sent stats_reset by then. */
#define EXP_START_DELAY_MS 5000U

/*
 * Called once the start-up is over. Prints "EXP,<name>,build" and creates the
 * tasks of the experiment of this build. Without EXP it does nothing.
 * LR5 step 8: in Platform/, beside os.h (the experiments are about FreeRTOS
 * tasks); print is how a line reaches the console (console_print of App/).
 * True if the experiment uses the sensors itself (bus_mutex, 9.3.1): then Imu,
 * Env and Camera must not start.
 */
bool experiments_start(void (*print)(const char *line));

/*
 * LR5, methodology 9.3: what an experiment build puts into an AO to break a
 * rule of the model on purpose (the EXP_ blocks in App/). The product never
 * calls them.
 */
void exp_block_ms(uint32_t ms); /* a blocking call: vTaskDelay (9.3.2) */
void exp_busy_us(uint32_t us);  /* work without blocking (9.3.3) */

#endif /* PLATFORM_EXPERIMENTS_H */
