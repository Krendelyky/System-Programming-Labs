/*
 * User button B1 as a test source of events (LR3, scenario "button 30-50 times
 * during a long operation"). The interrupt debounces the edges (button_edge)
 * and Platform/board.c posts every accepted press to the Controller AO as a
 * BUTTON event stamped with the time of the edge; the Controller measures how
 * long the press waited for it (button_note).
 */
#ifndef APP_BUTTON_H
#define APP_BUTTON_H

#include <stdbool.h>
#include <stdint.h>

/* A falling edge counts as a press only after this long without any edge:
 * contact bounce on press and on release stays below it. */
#define BUTTON_QUIET_US 50000U

typedef struct {
    /* written by the interrupt (button_edge) */
    volatile uint32_t presses; /* accepted presses                           */
    volatile uint32_t bounces; /* edges dropped by the debounce              */
    uint64_t last_edge_us;
    bool seen; /* an edge was seen since button_init */
    /* written by the Controller */
    volatile uint32_t handled;
    volatile uint32_t latency_max_us;
} button_t;

void button_init(button_t *b);

/* Interrupt context (board_button_fn_t): one edge of B1. True if it is a press
 * to report. */
bool button_edge(void *ctx, uint64_t t_us, bool pressed);

/* A press made at press_us is handled at now_us: counts it, keeps the longest
 * wait, returns this one in microseconds (never negative, saturates at 32 bits). */
uint32_t button_note(button_t *b, uint64_t press_us, uint64_t now_us);

#endif /* APP_BUTTON_H */
