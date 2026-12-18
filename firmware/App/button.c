#include "button.h"

#include <string.h>

void button_init(button_t *b)
{
    memset((void *)b, 0, sizeof *b);
}

bool button_edge(void *ctx, uint64_t t_us, bool pressed)
{
    button_t *b = ctx;
    const bool quiet = !b->seen || t_us - b->last_edge_us >= BUTTON_QUIET_US;
    b->seen = true;
    b->last_edge_us = t_us;
    if (!pressed) {
        return false; /* a release only restarts the quiet time */
    }
    if (!quiet) {
        b->bounces++;
        return false;
    }
    b->presses++;
    return true;
}

uint32_t button_note(button_t *b, uint64_t press_us, uint64_t now_us)
{
    b->handled++;
    const uint64_t wait = now_us > press_us ? now_us - press_us : 0U;
    const uint32_t latency = wait > UINT32_MAX ? UINT32_MAX : (uint32_t)wait;
    if (latency > b->latency_max_us) {
        b->latency_max_us = latency;
    }
    return latency;
}
