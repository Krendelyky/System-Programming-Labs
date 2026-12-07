#include "button.h"

#include <string.h>

void button_init(button_t *b)
{
    memset((void *)b, 0, sizeof *b);
}

void button_edge(void *ctx, uint64_t t_us, bool pressed)
{
    button_t *b = ctx;
    const bool quiet = !b->seen || t_us - b->last_edge_us >= BUTTON_QUIET_US;
    b->seen = true;
    b->last_edge_us = t_us;
    if (!pressed) {
        return; /* a release only restarts the quiet time */
    }
    if (!quiet) {
        b->bounces++;
        return;
    }
    b->presses++;
    if (b->pending) {
        b->lost++;
        return;
    }
    /* press_us first: the main loop reads it only after it sees pending. */
    b->press_us = t_us;
    b->pending = true;
}

bool button_take(button_t *b, uint64_t now_us, uint64_t *press_us, uint32_t *latency_us)
{
    if (!b->pending) {
        return false;
    }
    const uint64_t t = b->press_us;
    b->pending = false;
    b->handled++;
    const uint64_t wait = now_us > t ? now_us - t : 0U;
    const uint32_t latency = wait > UINT32_MAX ? UINT32_MAX : (uint32_t)wait;
    if (latency > b->latency_max_us) {
        b->latency_max_us = latency;
    }
    *press_us = t;
    *latency_us = latency;
    return true;
}
