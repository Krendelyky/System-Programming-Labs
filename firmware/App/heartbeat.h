/*
 * Heartbeat (LR5): the first active object. It blinks the green LED LD2 from a
 * periodic time event, so a glance at the board shows that QP/C runs on the
 * FreeRTOS kernel: the AO task, its queue and the tick hook all work.
 */
#ifndef APP_HEARTBEAT_H
#define APP_HEARTBEAT_H

#include "bus.h"
#include "qpc.h"

/** LED half period: 500 ms on, 500 ms off. */
#define HEARTBEAT_HALF_PERIOD_MS 500U

extern QActive * const AO_Heartbeat;

/** Constructor: call once before QActive_start(). led is the line it blinks. */
void Heartbeat_ctor(const gpio_line_t *led);

#endif /* APP_HEARTBEAT_H */
