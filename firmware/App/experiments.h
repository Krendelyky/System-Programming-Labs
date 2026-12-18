/*
 * OS scenarios of LR4: each one is a separate firmware build,
 * `make build EXP=<name>`, so the product firmware never carries them. The list
 * and the expected results are in docs/rtos-design.md, "Експерименти".
 *
 * Output: one line per measurement, "EXP,<name>,<key>=<value>,...". The run log
 * (tools/run_log.py) keeps them next to the STAT and COUNT lines.
 */
#ifndef APP_EXPERIMENTS_H
#define APP_EXPERIMENTS_H

/* The experiment tasks start this long after the boot: the product is up and
 * the run logger has sent stats_reset by then. */
#define EXP_START_DELAY_MS 5000U

/*
 * Called once the start-up is over. Prints "EXP,<name>,build" and creates the
 * tasks of the experiment of this build. Without EXP it does nothing.
 */
void experiments_start(void);

#endif /* APP_EXPERIMENTS_H */
