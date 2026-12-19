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

#endif /* PLATFORM_EXPERIMENTS_H */
