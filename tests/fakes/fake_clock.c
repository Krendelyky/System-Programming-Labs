#include "fake_clock.h"

static void delay_ms(void *ctx, uint32_t ms)
{
    fake_clock_t *fake = ctx;
    fake->now_ms += ms;
    fake->total_ms += ms;
    fake->delays++;
}

static uint32_t now_ms(void *ctx)
{
    return ((fake_clock_t *)ctx)->now_ms;
}

void fake_clock_init(fake_clock_t *fake)
{
    fake->clock.ctx = fake;
    fake->clock.delay_ms = delay_ms;
    fake->clock.now_ms = now_ms;
    fake->now_ms = 0;
    fake->total_ms = 0;
    fake->delays = 0;
}
