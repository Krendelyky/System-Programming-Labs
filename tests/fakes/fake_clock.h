/* Clock that never waits: delay_ms() only advances the fake time. */
#ifndef FAKE_CLOCK_H
#define FAKE_CLOCK_H

#include "bus.h"

typedef struct {
    sys_clock_t clock;
    uint32_t now_ms;   /* advanced by every delay */
    uint32_t total_ms; /* sum of all requested delays */
    size_t delays;     /* number of delay_ms() calls */
} fake_clock_t;

void fake_clock_init(fake_clock_t *fake);

#endif /* FAKE_CLOCK_H */
