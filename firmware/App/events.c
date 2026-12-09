#include "events.h"

#include <stdio.h>
#include <string.h>

#include "os.h"

void events_init(events_t *q, uint32_t boot)
{
    memset(q, 0, sizeof *q);
    q->boot = boot;
}

/* LR4: the IMU task pushes, the loop pops: the ring is changed in a critical
 * section (a few stores), the hook is called outside it. */
bool events_push(events_t *q, event_type_t type, uint64_t t_us, int32_t value)
{
    const event_t e = { .type = type, .boot = q->boot, .t_us = t_us, .value = value };
    os_critical_enter();
    if (q->count == EVENTS_CAPACITY) {
        q->dropped++;
        os_critical_exit();
        return false;
    }
    q->items[(q->head + q->count) % EVENTS_CAPACITY] = e;
    q->count++;
    os_critical_exit();
    if (q->on_push != NULL) {
        q->on_push(q->on_push_ctx, &e);
    }
    return true;
}

void events_on_push(events_t *q, void (*fn)(void *ctx, const event_t *e), void *ctx)
{
    q->on_push = fn;
    q->on_push_ctx = ctx;
}

bool events_pop(events_t *q, event_t *out)
{
    os_critical_enter();
    if (q->count == 0U) {
        os_critical_exit();
        return false;
    }
    *out = q->items[q->head];
    q->head = (q->head + 1U) % EVENTS_CAPACITY;
    q->count--;
    os_critical_exit();
    return true;
}

const char *event_name(event_type_t type)
{
    static const char *const names[EVENT_TYPE_COUNT] = {
        "shock",     "tilt", "rotation", "altitude",    "temperature",
        "vibration", "door", "light",    "sensor_lost", "sensor_back",
    };
    return (unsigned)type < EVENT_TYPE_COUNT ? names[type] : "unknown";
}

/* newlib-nano has no %llu: print seconds and microseconds separately. */
void event_format_time(char *buf, size_t size, uint64_t us)
{
    const unsigned long seconds = (unsigned long)(us / 1000000U);
    const unsigned long rest = (unsigned long)(us % 1000000U);
    if (seconds != 0UL) {
        (void)snprintf(buf, size, "%lu%06lu", seconds, rest);
    } else {
        (void)snprintf(buf, size, "%lu", rest);
    }
}

void event_format(char *buf, size_t size, const event_t *e)
{
    char t[24];
    event_format_time(t, sizeof t, e->t_us);
    (void)snprintf(buf, size, "EVT t_us=%s name=%s boot=%lu value=%ld", t, event_name(e->type),
                   (unsigned long)e->boot, (long)e->value);
}
