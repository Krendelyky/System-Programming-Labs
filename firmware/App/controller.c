/*
 * Controller AO: starting, then operating with disarmed and armed (cargo, site).
 * Detectors and settings are private to this AO; everything arrives as an event.
 */
#include "controller.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "experiments.h"
#include "console.h"
#include "i2c_bus.h"
#include "journal_ao.h"
#include "marker.h"
#include "monitor.h"
#include "sensors.h"
#include "signals.h"

typedef struct {
    QActive super;
    QTimeEvt boot;       /* one-shot: every AO has taken its initial transition */
    selftest_count_t selftest; /* of I2cBus and the Journal, for the summary */
    uint8_t ready;       /* READY events of the start-up that came */
    const controller_out_t *out;
    button_t *button;
    config_t cfg;        /* the settings, a copy that only this AO reads */
    events_t events;     /* raised by the detectors during one step */
    monitor_t monitor;   /* the detectors of FR-01..FR-08 */
    sensors_t input;     /* the latest readings, as the detectors read them */
    light_sample_t light;
} Controller;

static Controller l_ctl;

QActive * const AO_Controller = &l_ctl.super;

static QState Controller_initial(Controller * const me, void const * const par);
static QState Controller_starting(Controller * const me, QEvt const * const e);
static QState Controller_operating(Controller * const me, QEvt const * const e);
static QState Controller_disarmed(Controller * const me, QEvt const * const e);
static QState Controller_armed(Controller * const me, QEvt const * const e);
static QState Controller_cargo(Controller * const me, QEvt const * const e);
static QState Controller_site(Controller * const me, QEvt const * const e);

void Controller_ctor(button_t *button, const controller_out_t *out)
{
    Controller * const me = &l_ctl;
    QActive_ctor(&me->super, Q_STATE_CAST(&Controller_initial));
    QTimeEvt_ctorX(&me->boot, &me->super, CONTROLLER_BOOT_SIG, 0U);
    me->selftest = (selftest_count_t){ 0U, 0U };
    me->ready = 0U;
    me->out = out;
    me->button = button;
    me->cfg = config_default();
    memset(&me->input, 0, sizeof me->input);
    memset(&me->light, 0, sizeof me->light);
    events_init(&me->events, 0U);
    monitor_init(&me->monitor, &me->cfg, &me->events);
    me->monitor.light = &me->light;
}

void controller_config(const config_t *cfg, bool restart)
{
    if (l_ctl.super.prio == 0U) {
        return; /* the AO does not run (host tests of the console) */
    }
    ConfigEvt * const e = Q_NEW(ConfigEvt, CONFIG_SIG);
    e->cfg = *cfg;
    e->restart = restart;
    QACTIVE_POST(&l_ctl.super, &e->super, (void *)0);
}

controller_state_t controller_state(void)
{
    QAsm * const me = &l_ctl.super.super;
    if (l_ctl.super.prio == 0U) {
        return CONTROLLER_STARTING; /* the AO does not run: no state to ask */
    }
    if (QASM_IS_IN(me, Q_STATE_CAST(&Controller_cargo))) {
        return CONTROLLER_CARGO;
    }
    if (QASM_IS_IN(me, Q_STATE_CAST(&Controller_site))) {
        return CONTROLLER_SITE;
    }
    if (QASM_IS_IN(me, Q_STATE_CAST(&Controller_disarmed))) {
        return CONTROLLER_DISARMED;
    }
    return CONTROLLER_STARTING;
}

/* ------------------------------------------------------------------ steps */
/* An event goes to the Journal and, for an incident, to the Camera (FR-09,
 * FR-10). DBG_MARKER (FR-09 on the analyzer) rises with an incident; the Camera
 * lowers it once the picture is taken or refused. An event that finds no free
 * block is lost and counted (the samples keep the margin). */
#define INCIDENT_POOL_MARGIN 2U

static volatile uint32_t incidents_lost;

static void publish_incident(Controller * const me, const event_t *e)
{
    Q_UNUSED_PAR(me); /* the sender matters only with the Q_SPY trace */
    IncidentEvt * const i = Q_NEW_X(IncidentEvt, INCIDENT_POOL_MARGIN, INCIDENT_SIG);
    if (i == NULL) {
        incidents_lost++;
        return;
    }
    i->event = *e;
    if (event_is_incident(e->type)) {
        marker_hold();
    }
    QACTIVE_PUBLISH(&i->super, &me->super);
}

const volatile uint32_t *controller_events_lost(void)
{
    return &incidents_lost;
}

/* Every event the detectors raised: the EVT line first (FR-13), then the
 * product. One step of the "events" row. */
static void drain(Controller * const me)
{
    if (me->events.count == 0U) {
        return;
    }
    const uint64_t start_us = board_micros();
    event_t e;
    while (events_pop(&me->events, &e)) {
        char line[CONSOLE_PRINT_MAX];
        event_format(line, sizeof line, &e);
        console_print(line);
        publish_incident(me, &e);
    }
    me->out->ran(me->out->ctx, CONTROLLER_EVENTS, start_us, (uint32_t)(board_micros() - start_us));
}

/* The detectors over the readings of the event; one step of the "monitor" row. */
static void detect(Controller * const me)
{
    const uint64_t start_us = board_micros();
    const bool worked = monitor_run(&me->monitor, &me->input, start_us);
    if (worked) {
        me->out->ran(me->out->ctx, CONTROLLER_MONITOR, start_us,
                     (uint32_t)(board_micros() - start_us));
    }
    drain(me);
}

static void on_imu(Controller * const me, ImuSampleEvt const * const s)
{
#if defined(EXP_LONG_STEP)
    /* 9.3.3: 30 ms of work, without blocking, in every 10th sample step: a
     * press that comes meanwhile waits for the step to end. */
    static unsigned samples;
    if (++samples % 10U == 0U) {
        exp_busy_us(30000U);
    }
#endif
    if ((s->have & IMU_HAS_ACCEL) != 0U) {
        me->input.accel_mg = s->accel_mg;
        me->input.accel_count++;
    }
    if ((s->have & IMU_HAS_GYRO) != 0U) {
        me->input.rate_mdps = s->rate_mdps;
        me->input.rate_count++;
    }
    if ((s->have & IMU_HAS_MAG) != 0U) {
        me->input.mag_mgauss = s->mag_mgauss;
        me->input.mag_count++;
    }
    detect(me);
}

static void on_env(Controller * const me, EnvSampleEvt const * const s)
{
    me->input.air = s->air;
    me->input.air_count++;
    detect(me);
}

static void on_light(Controller * const me, LightSampleEvt const * const s)
{
    me->light.darkness = s->darkness;
    me->light.count++;
    detect(me);
}

/* B1: one EVT line, value = how long the press waited for this step (us).
 * DBG_MARKER rises at the start of the step: on the logic analyzer the time from
 * the edge of PC13 to the marker is the reaction (docs/qp-design.md). */
static void on_button(Controller * const me, board_button_evt_t const * const b)
{
    marker_hold();
    const uint64_t start_us = board_micros();
    const uint32_t latency_us = button_note(me->button, b->t_us, start_us);
    char t[24], line[CONSOLE_PRINT_MAX];
    event_format_time(t, sizeof t, b->t_us);
    (void)snprintf(line, sizeof line, "EVT t_us=%s name=button boot=%lu value=%lu", t,
                   (unsigned long)me->events.boot, (unsigned long)latency_us);
    console_print(line);
    marker_release();
    me->out->ran(me->out->ctx, CONTROLLER_BUTTON, start_us, (uint32_t)(board_micros() - start_us));
}

static void on_sensor(Controller * const me, SensorEvt const * const s, event_type_t type)
{
    (void)events_push(&me->events, type, s->t_us, s->addr7);
    drain(me);
}

/* The state the settings ask for. */
static QStateHandler state_for(Controller const * const me)
{
    if (!me->cfg.armed) {
        return Q_STATE_CAST(&Controller_disarmed);
    }
    return me->cfg.mode == MODE_SITE ? Q_STATE_CAST(&Controller_site)
                                     : Q_STATE_CAST(&Controller_cargo);
}

/* ----------------------------------------------------------------- states */
static QState Controller_initial(Controller * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    (void)me;
    QActive_subscribe(&me->super, IMU_SAMPLE_SIG);
    QActive_subscribe(&me->super, ENV_SAMPLE_SIG);
    QActive_subscribe(&me->super, LIGHT_SAMPLE_SIG);
    QActive_subscribe(&me->super, SENSOR_LOST_SIG);
    QActive_subscribe(&me->super, SENSOR_BACK_SIG);
    return Q_TRAN(&Controller_starting);
}

/* The start-up asks an owner of a bus to start; an AO that does not run (host
 * tests) is not asked. */
static void start_owner(Controller * const me, QActive *owner, QSignal sig)
{
    if (owner->prio == 0U) {
        return;
    }
    StartEvt * const s = Q_NEW(StartEvt, sig);
    s->reply_to = &me->super;
    QACTIVE_POST(owner, &s->super, &me->super);
}

#define READY_I2C     0x01U
#define READY_JOURNAL 0x02U

/* The self-test summary, the end of the frame, then the product goes on. */
static QState finish_start(Controller * const me)
{
    char line[CONSOLE_PRINT_MAX];
    (void)snprintf(line, sizeof line, "SELFTEST,summary,%s,pass=%u,fail=%u",
                   me->selftest.fail == 0U ? "OK" : "FAIL", me->selftest.pass,
                   me->selftest.fail);
    console_print(line);
    console_print("========================================");
    monitor_reset(&me->monitor);
    if (me->out->started != NULL) {
        me->out->started(me->out->ctx);
    }
    return Q_TRAN(&Controller_operating);
}

/* The start-up of the product (docs/qp-design.md, "Старт"): one tick after the
 * AOs start (so the Console runs and prints), the header; then I2cBus runs its
 * start-up and the Journal its own, one after the other so that their lines do
 * not mix. The READY events bring the self-test counts, the boot number and the
 * stored settings. Samples and presses are ignored meanwhile, as the B1 handler
 * of LR4 was registered only at the end of the start. */
static QState Controller_starting(Controller * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        QTimeEvt_armX(&me->boot, 1U, 0U);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->boot);
        return Q_HANDLED();
    case CONTROLLER_BOOT_SIG:
        console_print("");
        console_print("========================================");
        console_print("hello from STM32 Nucleo-F411RE!");
        start_owner(me, AO_I2cBus, I2C_START_SIG);
        return Q_HANDLED();
    case I2C_READY_SIG:
    case JOURNAL_READY_SIG: {
        ReadyEvt const * const r = Q_EVT_CAST(ReadyEvt);
        me->selftest.pass += r->pass;
        me->selftest.fail += r->fail;
        if (e->sig == I2C_READY_SIG) {
            me->ready |= READY_I2C;
            start_owner(me, AO_Journal, JOURNAL_START_SIG);
        } else {
            me->ready |= READY_JOURNAL;
            me->cfg = r->cfg;
            events_init(&me->events, r->boot);
        }
        if (me->ready == (READY_I2C | READY_JOURNAL)) {
            return finish_start(me);
        }
        return Q_HANDLED();
    }
    case IMU_SAMPLE_SIG:
    case ENV_SAMPLE_SIG:
    case LIGHT_SAMPLE_SIG:
    case SENSOR_LOST_SIG:
    case SENSOR_BACK_SIG:
    case BUTTON_SIG:
    case CONFIG_SIG:
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

/* What every running state shares. A change of the settings that asks for a
 * restart moves to the state the new settings call for, through its entry
 * actions, which make the detectors forget. */
static QState Controller_operating(Controller * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_INIT_SIG:
        return Q_TRAN(state_for(me));
    case BUTTON_SIG:
        on_button(me, Q_EVT_CAST(board_button_evt_t));
        return Q_HANDLED();
    case SENSOR_LOST_SIG:
        on_sensor(me, Q_EVT_CAST(SensorEvt), EVENT_SENSOR_LOST);
        return Q_HANDLED();
    case SENSOR_BACK_SIG:
        on_sensor(me, Q_EVT_CAST(SensorEvt), EVENT_SENSOR_BACK);
        return Q_HANDLED();
    case CONFIG_SIG: {
        ConfigEvt const * const c = Q_EVT_CAST(ConfigEvt);
        me->cfg = c->cfg;
        return c->restart ? Q_TRAN(state_for(me)) : Q_HANDLED();
    }
    default:
        return Q_SUPER(&QHsm_top);
    }
}

/* Disarmed: nothing is detected, the readings are dropped. */
static QState Controller_disarmed(Controller * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        monitor_reset(&me->monitor);
        return Q_HANDLED();
    case IMU_SAMPLE_SIG:
    case ENV_SAMPLE_SIG:
    case LIGHT_SAMPLE_SIG:
        return Q_HANDLED();
    default:
        return Q_SUPER(&Controller_operating);
    }
}

/* Armed: the readings go to the detectors of the mode. */
static QState Controller_armed(Controller * const me, QEvt const * const e)
{
    switch (e->sig) {
    case IMU_SAMPLE_SIG:
        on_imu(me, Q_EVT_CAST(ImuSampleEvt));
        return Q_HANDLED();
    case ENV_SAMPLE_SIG:
        on_env(me, Q_EVT_CAST(EnvSampleEvt));
        return Q_HANDLED();
    case LIGHT_SAMPLE_SIG:
        on_light(me, Q_EVT_CAST(LightSampleEvt));
        return Q_HANDLED();
    default:
        return Q_SUPER(&Controller_operating);
    }
}

/* Cargo: shock, tilt, rotation, height, temperature (monitor.c, by cfg.mode).
 * Entered on arming and on every restart: the detectors start from nothing. */
static QState Controller_cargo(Controller * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        monitor_reset(&me->monitor);
        return Q_HANDLED();
    default:
        return Q_SUPER(&Controller_armed);
    }
}

/* Site: vibration, door, light. */
static QState Controller_site(Controller * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        monitor_reset(&me->monitor);
        return Q_HANDLED();
    default:
        return Q_SUPER(&Controller_armed);
    }
}
