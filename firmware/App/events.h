/*
 * Incident events (FR-01..FR-08) and their queue between the detectors and the
 * consumers (log line, journal). FR-13: no RTC, an event is stamped with the
 * boot number and the time since that boot.
 *
 * LR5: the queue is a plain ring that belongs to the Controller AO alone: the
 * detectors put the events in during one run-to-completion step and the
 * Controller takes them out again before the step ends. No other task touches it.
 */
#ifndef APP_EVENTS_H
#define APP_EVENTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EVENTS_CAPACITY 16U

typedef enum {
    EVENT_SHOCK = 0,   /* value: peak acceleration, mg          */
    EVENT_TILT,        /* value: angle from the armed pose, deg */
    EVENT_ROTATION,    /* value: peak angular rate, dps         */
    EVENT_ALTITUDE,    /* value: height change, dm (signed)     */
    EVENT_TEMPERATURE, /* value: temperature, 0.1 degC          */
    EVENT_VIBRATION,   /* value: RMS acceleration, mg           */
    EVENT_DOOR,        /* value: field change, mgauss           */
    EVENT_LIGHT,       /* value: brightness ratio, percent      */
    EVENT_SENSOR_LOST, /* value: 7-bit I2C address              */
    EVENT_SENSOR_BACK, /* value: 7-bit I2C address              */
    EVENT_TYPE_COUNT
} event_type_t;

typedef struct {
    event_type_t type;
    uint32_t boot; /* boot number */
    uint64_t t_us; /* time since that boot */
    int32_t value;
} event_t;

typedef struct {
    event_t items[EVENTS_CAPACITY];
    size_t head, count;
    uint32_t boot;
    uint32_t dropped; /* events lost because the queue was full */
    /* Called for every event that got into the queue (may be NULL). */
    void (*on_push)(void *ctx, const event_t *e);
    void *on_push_ctx;
} events_t;

/* An empty queue; clears the counters and the on_push hook. */
void events_init(events_t *q, uint32_t boot);

void events_on_push(events_t *q, void (*fn)(void *ctx, const event_t *e), void *ctx);

/* False (and counted in dropped) if the queue is full: old events are kept. */
bool events_push(events_t *q, event_type_t type, uint64_t t_us, int32_t value);

/* The oldest event, without waiting. */
bool events_pop(events_t *q, event_t *out);

/* Events waiting now. */
size_t events_pending(events_t *q);

const char *event_name(event_type_t type);

/* Sensor loss and return are logged but are no reason for a picture. */
bool event_is_incident(event_type_t type);

/* Microseconds as a plain decimal number; newlib-nano cannot print 64 bits. */
void event_format_time(char *buf, size_t size, uint64_t us);

/* "EVT t_us=<us> name=<name> boot=<n> value=<v>" (LR3 section 5.2). */
void event_format(char *buf, size_t size, const event_t *e);

#endif /* APP_EVENTS_H */
