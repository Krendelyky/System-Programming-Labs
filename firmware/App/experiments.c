/*
 * OS scenarios of LR4 (stage 5). Built only with `make build EXP=<name>`
 * (firmware/Makefile defines EXPERIMENT and EXP_<NAME>); the product build and
 * the host tests see an empty experiments_start().
 */
#include "experiments.h"

#ifdef EXPERIMENT

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "os.h"

static events_t *exp_events;

/* "EXP,<name>,..." in one console write. */
__attribute__((format(printf, 1, 2)))
static void exp_line(const char *fmt, ...)
{
    char buf[128];
    int n = snprintf(buf, sizeof buf, "EXP,%s,", EXPERIMENT);
    if (n < 0 || (size_t)n >= sizeof buf - 2U) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    const int m = vsnprintf(&buf[n], sizeof buf - 2U - (size_t)n, fmt, args);
    va_end(args);
    size_t len = (size_t)n + (m < 0 ? 0U : (size_t)m);
    if (len > sizeof buf - 3U) {
        len = sizeof buf - 3U;
    }
    buf[len] = '\r';
    buf[len + 1U] = '\n';
    board_console_write(buf, len + 2U);
}

/* Keeps the CPU for us microseconds without blocking (work, not waiting). */
__attribute__((unused))
static void busy_us(uint32_t us)
{
    const uint64_t start = board_micros();
    while (board_micros() - start < us) {
    }
}

/* ------------------------------------------------------------------ empty */
#if defined(EXP_EMPTY)
/* Checks the build itself: the product with nothing added but the EXP line. */
static void start(void)
{
}

#else
#error "unknown EXP: see the list in App/experiments.c and docs/rtos-design.md"
#endif

void experiments_start(events_t *events)
{
    exp_events = events;
    exp_line("build");
    start();
}

#else /* !EXPERIMENT */

void experiments_start(events_t *events)
{
    (void)events;
}

#endif
