#include "sched.h"

void sched_init(sched_t *s, sched_task_t *tasks, size_t count, const sys_clock_t *clk)
{
    s->tasks = tasks;
    s->count = count;
    s->clk = clk;
    const uint32_t now = clk->now_ms(clk->ctx);
    for (size_t i = 0; i < count; i++) {
        tasks[i].next_ms = now;
        tasks[i].runs = 0;
        tasks[i].missed = 0;
    }
}

/* Wrap-safe "now is at or after t" for a 32-bit millisecond clock. */
static bool reached(uint32_t now, uint32_t t)
{
    return (int32_t)(now - t) >= 0;
}

void sched_pass(sched_t *s)
{
    for (size_t i = 0; i < s->count; i++) {
        sched_task_t *t = &s->tasks[i];
        if (t->period_ms != 0U) {
            const uint32_t now = s->clk->now_ms(s->clk->ctx);
            if (!reached(now, t->next_ms)) {
                continue;
            }
            /* Keep the phase: the next run is a whole number of periods later.
             * Periods already gone are counted, not run in a burst. */
            const uint32_t late = (now - t->next_ms) / t->period_ms;
            t->missed += late;
            t->next_ms += (late + 1U) * t->period_ms;
        }
        t->runs++;
        (void)t->run(t->ctx);
    }
}
