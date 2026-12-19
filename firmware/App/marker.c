#include "marker.h"

#include "board.h"
#include "qpc.h" /* LR5 step 8: QF_CRIT_*, not os.h */

static uint32_t holds;
static int dropped; /* pin low by marker_drop() with a hold open */

static void write_pin(int level)
{
    const gpio_line_t *m = board_debug_marker();
    m->write(m->ctx, level);
}

void marker_init(void)
{
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    holds = 0;
    dropped = 0;
    write_pin(0);
    QF_CRIT_EXIT();
}

/* The pin is written inside the critical section, so the level always matches
 * the count even when two tasks change it at once. */
void marker_hold(void)
{
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    if (holds++ == 0U || dropped) {
        dropped = 0; /* a new hold ends the drop of another one */
        write_pin(1);
    }
    QF_CRIT_EXIT();
}

void marker_release(void)
{
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    if (holds != 0U && --holds == 0U) {
        write_pin(0);
    }
    QF_CRIT_EXIT();
}

void marker_drop(void)
{
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    if (holds == 1U) {
        dropped = 1;
        write_pin(0);
    }
    QF_CRIT_EXIT();
}

void marker_raise(void)
{
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    if (holds != 0U) {
        dropped = 0;
        write_pin(1);
    }
    QF_CRIT_EXIT();
}

uint32_t marker_holds(void)
{
    return holds;
}
