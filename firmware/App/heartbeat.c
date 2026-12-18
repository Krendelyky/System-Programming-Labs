/*
 * Heartbeat AO: two states, off and on, switched by one periodic time event.
 * Only the QP API is used here; the LED is a gpio_line_t from the board.
 */
#include "heartbeat.h"

#include "board.h"
#include "signals.h"

typedef struct {
    QActive super; /* base class: always the first member */
    QTimeEvt tick; /* one-shot, re-armed on every TICK */
    const gpio_line_t *led;
} Heartbeat;

static Heartbeat l_heartbeat;

QActive * const AO_Heartbeat = &l_heartbeat.super;

static QState Heartbeat_initial(Heartbeat * const me, void const * const par);
static QState Heartbeat_off(Heartbeat * const me, QEvt const * const e);
static QState Heartbeat_on(Heartbeat * const me, QEvt const * const e);

void Heartbeat_ctor(const gpio_line_t *led)
{
    Heartbeat * const me = &l_heartbeat;
    QActive_ctor(&me->super, Q_STATE_CAST(&Heartbeat_initial));
    QTimeEvt_ctorX(&me->tick, &me->super, HEARTBEAT_TICK_SIG, 0U);
    me->led = led;
}

/*
 * One-shot, re-armed in the handler, not periodic: a periodic time event keeps
 * posting while the AO cannot run. Found on the stand: the LR4 console task
 * (priority 2) busy-waits in HAL_UART_Transmit for seconds while it prints a
 * snap frame, Heartbeat (1) gets no CPU, and its periodic TICK filled the queue
 * (FATAL qp qf_port:630). Re-armed, there is never more than one TICK queued.
 */
static void arm(Heartbeat * const me)
{
    QTimeEvt_armX(&me->tick, board_ms_to_ticks(HEARTBEAT_HALF_PERIOD_MS), 0U);
}

static QState Heartbeat_initial(Heartbeat * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    arm(me);
    return Q_TRAN(&Heartbeat_off);
}

static QState Heartbeat_off(Heartbeat * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        me->led->write(me->led->ctx, 0);
        return Q_HANDLED();
    case HEARTBEAT_TICK_SIG:
        arm(me);
        return Q_TRAN(&Heartbeat_on);
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState Heartbeat_on(Heartbeat * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        me->led->write(me->led->ctx, 1);
        return Q_HANDLED();
    case HEARTBEAT_TICK_SIG:
        arm(me);
        return Q_TRAN(&Heartbeat_off);
    default:
        return Q_SUPER(&QHsm_top);
    }
}
