/* Delay that only adds up the requested time. */
#ifndef FAKE_DELAY_H
#define FAKE_DELAY_H

#include "bus.h"

typedef struct {
    delay_if_t delay;
    uint32_t total_ms;
} fake_delay_t;

void fake_delay_init(fake_delay_t *fake);

#endif /* FAKE_DELAY_H */
