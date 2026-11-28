#include "fake_delay.h"

static void delay_ms(void *ctx, uint32_t ms)
{
    ((fake_delay_t *)ctx)->total_ms += ms;
}

void fake_delay_init(fake_delay_t *fake)
{
    fake->delay.ctx = fake;
    fake->delay.delay_ms = delay_ms;
    fake->total_ms = 0;
}
