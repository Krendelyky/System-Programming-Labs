/*
 * Camera AO: starting, then active with idle, waiting and storing
 * (docs/qp-design.md).
 */
#include "camera.h"

#include <stdio.h>

#include "board.h"
#include "console.h"
#include "i2c_bus.h"
#include "journal_ao.h"
#include "marker.h"
#include "signals.h"

typedef struct {
    QActive super;
    QTimeEvt light;   /* one-shot: the next light sample */
    QTimeEvt timeout; /* one-shot: no frame start came */
    QActive *bus;
    snapshot_t *snap;
    const camera_meter_t *meter;
    event_t pending; /* the incident whose picture is under way */
    bool for_console; /* the frame under way is the snap command's */
} Camera;

static Camera l_camera;

QActive * const AO_Camera = &l_camera.super;

static QState Camera_initial(Camera * const me, void const * const par);
static QState Camera_starting(Camera * const me, QEvt const * const e);
static QState Camera_active(Camera * const me, QEvt const * const e);
static QState Camera_idle(Camera * const me, QEvt const * const e);
static QState Camera_waiting(Camera * const me, QEvt const * const e);
static QState Camera_storing(Camera * const me, QEvt const * const e);

void Camera_ctor(QActive *bus, snapshot_t *snap, const camera_meter_t *meter)
{
    Camera * const me = &l_camera;
    QActive_ctor(&me->super, Q_STATE_CAST(&Camera_initial));
    QTimeEvt_ctorX(&me->light, &me->super, CAMERA_LIGHT_SIG, 0U);
    QTimeEvt_ctorX(&me->timeout, &me->super, CAMERA_TIMEOUT_SIG, 0U);
    me->bus = bus;
    me->snap = snap;
    me->meter = meter;
    me->for_console = false;
}

bool camera_snap(void)
{
    static const QEvt snap = QEVT_INITIALIZER(CAMERA_SNAP_SIG);
    if (l_camera.super.prio == 0U) {
        return false;
    }
    return QACTIVE_POST_X(AO_Camera, &snap, 1U, (void *)0);
}

void camera_snap_done(void)
{
    static const QEvt done = QEVT_INITIALIZER(STORE_DONE_SIG);
    QACTIVE_POST(AO_Camera, &done, (void *)0);
}

/* The answer to snap; true if the frame went with it (the Console has it). */
static bool snap_done(Camera * const me, bus_status_t st, const board_cam_frame_info_t *info,
                      const uint8_t *frame)
{
    Q_UNUSED_PAR(me); /* the sender matters only with the Q_SPY trace */
    SnapDoneEvt * const d = Q_NEW_X(SnapDoneEvt, 1U, SNAP_DONE_SIG);
    if (d == NULL) {
        return false;
    }
    d->status = (uint8_t)st;
    d->info = info != NULL ? *info : (board_cam_frame_info_t){ 0 };
    d->frame = st == BUS_OK ? frame : NULL;
    if (!QACTIVE_POST_X(AO_Console, &d->super, 2U, &me->super)) {
        return false; /* recycled by QP */
    }
    return d->frame != NULL;
}

/* ---------------------------------------------------------------- actions */
static void ran(Camera * const me, camera_kind_t kind, uint64_t start_us)
{
    me->meter->ran(me->meter->ctx, kind, start_us, (uint32_t)(board_micros() - start_us));
}

/* The record of an incident without a picture; its marker hold ends. */
static void record_without_picture(Camera * const me, const event_t *e)
{
    (void)me;
    (void)journal_store(e, NULL, 0U, (QActive *)0);
    marker_release();
}

/* An incident that cannot have a picture now (counted by the caller). Events
 * that are no incidents (a sensor lost or back) are the Journal's alone. */
static bool is_incident(QEvt const * const e)
{
    return event_is_incident(Q_EVT_CAST(IncidentEvt)->event.type);
}

static void capture_done_line(void)
{
    char t[24], line[CONSOLE_PRINT_MAX];
    event_format_time(t, sizeof t, board_micros());
    (void)snprintf(line, sizeof line, "EVT t_us=%s name=capture_done", t);
    console_print(line);
}

/* One SCCB read of the exposure, through the owner of the bus. */
static void ask_light(Camera * const me)
{
    I2cReqEvt * const r = Q_NEW(I2cReqEvt, I2C_REQ_SIG);
    r->reply_to = &me->super;
    r->op = I2C_BUS_CAM_EXPOSURE;
    r->req_us = board_micros();
    QACTIVE_POST(me->bus, &r->super, &me->super);
}

static void publish_light(Camera * const me, uint32_t darkness)
{
    Q_UNUSED_PAR(me); /* the sender matters only with the Q_SPY trace */
    LightSampleEvt * const e = Q_NEW(LightSampleEvt, LIGHT_SAMPLE_SIG);
    e->t_us = board_micros();
    e->darkness = darkness;
    QACTIVE_PUBLISH(&e->super, &me->super);
}

/* ----------------------------------------------------------------- states */
static QState Camera_initial(Camera * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    QActive_subscribe(&me->super, INCIDENT_SIG);
    board_camera_frame_start_to(&me->super, (QSignal)CAMERA_FRAME_SIG);
    return Q_TRAN(&Camera_starting);
}

/* The bus and the camera belong to the start-up (reset, self-test, CLKRC).
 * An incident cannot come yet: the Controller is starting too. */
static QState Camera_starting(Camera * const me, QEvt const * const e)
{
    (void)me;
    switch (e->sig) {
    case CAMERA_START_SIG:
        return Q_TRAN(&Camera_active);
    default:
        return Q_SUPER(&QHsm_top);
    }
}

/* The light once a second in every substate. An incident while the Journal
 * still writes the frame is recorded without a picture (snap_busy). */
static QState Camera_active(Camera * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        QTimeEvt_armX(&me->light, board_ms_to_ticks(LIGHT_PERIOD_MS), 0U);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->light);
        return Q_HANDLED();
    case Q_INIT_SIG:
        return Q_TRAN(&Camera_idle);
    case CAMERA_LIGHT_SIG:
        QTimeEvt_armX(&me->light, board_ms_to_ticks(LIGHT_PERIOD_MS), 0U);
        ask_light(me);
        return Q_HANDLED();
    case I2C_DONE_SIG: {
        I2cDoneEvt const * const d = Q_EVT_CAST(I2cDoneEvt);
        if (d->op == I2C_BUS_CAM_EXPOSURE && d->status == BUS_OK) {
            /* The "light" row: the SCCB read itself, as the read in the task of LR4. */
            me->meter->ran(me->meter->ctx, CAMERA_LIGHT, d->req_us, d->bus_us);
            publish_light(me, d->darkness);
        }
        return Q_HANDLED();
    }
    case INCIDENT_SIG:
        if (is_incident(e)) {
            me->snap->busy++;
            record_without_picture(me, &Q_EVT_CAST(IncidentEvt)->event);
        }
        return Q_HANDLED();
    case CAMERA_SNAP_SIG: /* a picture is under way: no frame for the console */
        (void)snap_done(me, BUS_ERR_BUSY, NULL, NULL);
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

/* No picture under way: an incident starts one, if 3 s have passed. */
static QState Camera_idle(Camera * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        me->for_console = false;
        return Q_HANDLED();
#if defined(EXP_SHORT_TIMEOUT)
    case CAMERA_FRAME_SIG: /* 9.3.6: a frame start after its timeout: not a picture */
        board_camera_wait_frame(false);
        console_print("EXP,short_timeout,late_frame=ignored_in_idle");
        return Q_HANDLED();
#endif
    case CAMERA_SNAP_SIG: /* no rate limit and no record: a frame to look at */
        me->for_console = true;
        return Q_TRAN(&Camera_waiting);
    case INCIDENT_SIG: {
        if (!is_incident(e)) {
            return Q_HANDLED();
        }
        const event_t *ev = &Q_EVT_CAST(IncidentEvt)->event;
        if (!snapshot_allowed(me->snap, board_clock()->now_ms(board_clock()->ctx))) {
            record_without_picture(me, ev);
            return Q_HANDLED();
        }
        me->pending = *ev;
        return Q_TRAN(&Camera_waiting);
    }
    default:
        return Q_SUPER(&Camera_active);
    }
}

/* Waits for the start of a frame (up to one frame period, 0.4 s) without
 * spinning: the VSYNC interrupt posts it. */
static QState Camera_waiting(Camera * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        QTimeEvt_armX(&me->timeout, board_ms_to_ticks(CAMERA_FRAME_WAIT_MS), 0U);
        board_camera_wait_frame(true);
        return Q_HANDLED();
    case Q_EXIT_SIG:
#if !defined(EXP_SHORT_TIMEOUT) /* 9.3.6: the frame start may still come, in idle */
        board_camera_wait_frame(false);
#endif
        (void)QTimeEvt_disarm(&me->timeout);
        return Q_HANDLED();
    case CAMERA_FRAME_SIG: {
        const uint64_t start_us = board_micros();
        board_cam_frame_info_t info;
        const bus_status_t st =
            board_camera_read_started(me->snap->frame, sizeof me->snap->frame, 4U, &info);
        if (st == BUS_ERR_BUSY) { /* got the CPU too late: the next frame */
            board_camera_wait_frame(true);
            return Q_HANDLED();
        }
        if (me->for_console) {
            return snap_done(me, st, &info, me->snap->frame) ? Q_TRAN(&Camera_storing)
                                                             : Q_TRAN(&Camera_idle);
        }
        ran(me, CAMERA_SNAPSHOT, start_us);
        if (st != BUS_OK) {
            me->snap->failed++;
            record_without_picture(me, &me->pending);
            return Q_TRAN(&Camera_idle);
        }
        me->snap->taken++;
        marker_release();
        capture_done_line();
        if (!journal_store(&me->pending, me->snap->frame, sizeof me->snap->frame, &me->super)) {
            return Q_TRAN(&Camera_idle); /* lost: the frame is free at once */
        }
        return Q_TRAN(&Camera_storing);
    }
    case INCIDENT_SIG: /* a picture is under way: within its 3 s anyway */
        if (is_incident(e)) {
            me->snap->limited++;
            record_without_picture(me, &Q_EVT_CAST(IncidentEvt)->event);
        }
        return Q_HANDLED();
    case CAMERA_TIMEOUT_SIG:
        if (me->for_console) {
            (void)snap_done(me, BUS_ERR_TIMEOUT, NULL, NULL);
            return Q_TRAN(&Camera_idle);
        }
        me->snap->failed++;
        record_without_picture(me, &me->pending);
        return Q_TRAN(&Camera_idle);
    default:
        return Q_SUPER(&Camera_active);
    }
}

/* The Journal writes the frame, or the Console prints the frame of snap: no
 * new frame is taken over it. */
static QState Camera_storing(Camera * const me, QEvt const * const e)
{
    switch (e->sig) {
    case STORE_DONE_SIG:
        return Q_TRAN(&Camera_idle);
    default:
        return Q_SUPER(&Camera_active);
    }
}
