/*
 * Heartbeat AO: two states, off and on, switched by one periodic time event.
 * Only the QP API is used here; the LED is a gpio_line_t from the board.
 */
#include "heartbeat.h"

#include "board.h"
#include "signals.h"

typedef struct {
    QActive super; /* base class: always the first member */
    QTimeEvt tick; /* periodic, every HEARTBEAT_HALF_PERIOD_MS */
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

static QState Heartbeat_initial(Heartbeat * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    const uint32_t half = board_ms_to_ticks(HEARTBEAT_HALF_PERIOD_MS);
    QTimeEvt_armX(&me->tick, half, half);
    return Q_TRAN(&Heartbeat_off);
}

static QState Heartbeat_off(Heartbeat * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        me->led->write(me->led->ctx, 0);
        return Q_HANDLED();
    case HEARTBEAT_TICK_SIG:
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
        return Q_TRAN(&Heartbeat_off);
    default:
        return Q_SUPER(&QHsm_top);
    }
}
