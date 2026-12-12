/*
 * User button B1 as a test source of events (LR3, scenario "button 30-50 times
 * during a long operation"). The interrupt only stamps the press; the main loop
 * picks it up later, and the difference is the reaction time of the loop.
 * LR4: the interrupt also wakes the button task, so the difference is the time
 * from the press to that task running.
 *
 * One press can wait at a time. A press that comes while the previous one is
 * still waiting is counted in lost: that is exactly what a busy super loop does.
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
    volatile uint32_t presses; /* accepted presses                          */
    volatile uint32_t bounces; /* edges dropped by the debounce             */
    volatile uint32_t lost;    /* presses while the previous one was waiting */
    volatile uint64_t press_us;
    volatile bool pending; /* press_us is valid; cleared by button_take */
    uint64_t last_edge_us;
    bool seen; /* an edge was seen since button_init */
    /* written by the main loop */
    uint32_t handled;
    uint32_t latency_max_us;
} button_t;

void button_init(button_t *b);

/* Interrupt context (board_button_fn_t): one edge of B1. */
void button_edge(void *ctx, uint64_t t_us, bool pressed);

/* Main loop: the waiting press, if any. latency_us = now_us - press time. */
bool button_take(button_t *b, uint64_t now_us, uint64_t *press_us, uint32_t *latency_us);

#endif /* APP_BUTTON_H */
