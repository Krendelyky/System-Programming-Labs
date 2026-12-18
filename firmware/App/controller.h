/*
 * Controller (LR5): the active object that decides what the device does with
 * what the sensors report (FR-01..FR-08, FR-11..FR-13).
 *
 * Input: IMU_SAMPLE, ENV_SAMPLE and LIGHT_SAMPLE feed the detectors of the
 * selected mode; SENSOR_LOST and SENSOR_BACK become events of their own; BUTTON
 * comes from the B1 interrupt (Platform/board.c) with the time of the edge;
 * CONFIG brings the settings the console changed. The detectors, the settings
 * they use and the events they raise belong to this AO alone.
 *
 * Output: every event is one EVT line (console_print), then it goes to the
 * output hook of the product. The hook is the LR4 path to the journal and the
 * camera and goes away when Journal and Camera take INCIDENT themselves.
 *
 * States: starting (the start-up of the product: the header, then I2cBus and
 * the Journal run their start-ups one after the other, then the self-test
 * summary; samples and the button are ignored meanwhile) and operating with disarmed and armed; armed has cargo
 * and site, the two modes of the detectors. operating handles BUTTON, SENSOR_*
 * and CONFIG once for all of them.
 */
#ifndef APP_CONTROLLER_H
#define APP_CONTROLLER_H

#include <stdbool.h>
#include <stdint.h>

#include "button.h"
#include "config.h"
#include "events.h"
#include "qpc.h"

/* The measurement rows of the Controller (LR3 STAT lines). */
typedef enum { CONTROLLER_MONITOR = 0, CONTROLLER_EVENTS, CONTROLLER_BUTTON,
               CONTROLLER_KIND_COUNT } controller_kind_t;

/* Where the Controller reports to the product; called from the Controller task. */
typedef struct {
    /* A step of kind began at start_us and took spent_us. */
    void (*ran)(void *ctx, controller_kind_t kind, uint64_t start_us, uint32_t spent_us);
    /* An event was raised and printed: the product journals it and, for an
     * incident, takes a picture (FR-09, FR-10). */
    void (*event)(void *ctx, const event_t *e);
    /* The start-up is over (summary printed): the product lets the rest run.
     * May be NULL. */
    void (*started)(void *ctx);
    void *ctx;
} controller_out_t;

typedef enum {
    CONTROLLER_STARTING = 0,
    CONTROLLER_DISARMED,
    CONTROLLER_CARGO,
    CONTROLLER_SITE,
} controller_state_t;

extern QActive * const AO_Controller;

/** Constructor: call once before QActive_start(). button: the counters of B1
 *  that the interrupt fills; out: where events and measurements go. */
void Controller_ctor(button_t *button, const controller_out_t *out);

/** The console changed the settings. restart: the detectors forget the armed
 *  pose and their history (arming, mode). Ignored until the AO runs. */
void controller_config(const config_t *cfg, bool restart);

/** The camera task has a new brightness (FR-08). Any task may call it. */
void controller_light(uint32_t darkness);

/** Where the Controller is, for the tests. */
controller_state_t controller_state(void);

#endif /* APP_CONTROLLER_H */
