/*
 * DBG_MARKER (PB0) shared by the tasks that raise it (LR4).
 *
 * In the super loop one thing at a time drove the pin: a console command or an
 * incident waiting for its picture. Under the OS they overlap (the console,
 * events and camera tasks run side by side), and a command ending in the middle
 * of an incident pulled the FR-09 pulse low too early. Now every user holds the
 * marker: the pin is high while at least one hold is open, so a pulse is never
 * cut short; an overlap can only make it longer.
 */
#ifndef APP_MARKER_H
#define APP_MARKER_H

#include <stdint.h>

/* Pin low, no holds. */
void marker_init(void);

/* Opens a hold; the first one raises the pin. */
void marker_hold(void);

/* Closes a hold; the last one lowers the pin. Extra calls are ignored. */
void marker_release(void);

/*
 * For a measurement that draws pulses inside its own hold (swcost): drop takes
 * the pin low only while that hold is the only one, so a pulse of another user
 * (FR-09) is never cut; raise puts it back while any hold is open.
 */
void marker_drop(void);
void marker_raise(void);

/* Open holds, for the tests. */
uint32_t marker_holds(void);

#endif /* APP_MARKER_H */
