/*
 * Console AO: idle and sending, no hierarchy (docs/qp-design.md). Only the QP
 * API and board.h are used here; the transmit ring and the line editing live
 * in the board, behind the USART2 interrupt.
 */
#include "console.h"

#include <string.h>

#include "board.h"
#include "signals.h"

/* A print leaves two free events for the typed lines (the interrupt takes them
 * without a margin) and two queue entries: the interrupt posts the static
 * TX_DONE without a margin, and a second one may follow before the first is
 * taken. Lines leave the queue entries too (LINE_QUEUE_MARGIN in board.c). */
#define PRINT_POOL_MARGIN  2U
#define PRINT_QUEUE_MARGIN 2U

typedef struct {
    QActive super; /* base class: always the first member */
    QEQueue deferred; /* PRINTs waiting for room in the ring, oldest first */
    QEvtPtr deferred_sto[CONSOLE_DEFER_LEN];
    bool recalling;               /* the next PRINT is the recalled one */
    const console_hooks_t *hooks; /* NULL until CONSOLE_START */
} Console;

static Console l_console;

QActive * const AO_Console = &l_console.super;

QEQueue const *console_deferred(void)
{
    return &l_console.deferred;
}

static const console_hooks_t *volatile start_hooks; /* set before START is posted */
static volatile bool running;      /* initial transition done: PRINT goes through the AO */
static volatile uint32_t print_lost;

static QEvt const start_evt = QEVT_INITIALIZER(CONSOLE_START_SIG);

static QState Console_initial(Console * const me, void const * const par);
static QState Console_idle(Console * const me, QEvt const * const e);
static QState Console_sending(Console * const me, QEvt const * const e);

void Console_ctor(void)
{
    Console * const me = &l_console;
    QActive_ctor(&me->super, Q_STATE_CAST(&Console_initial));
    QEQueue_init(&me->deferred, me->deferred_sto, Q_DIM(me->deferred_sto));
    me->recalling = false;
    me->hooks = NULL;
}

static void lost_one(void)
{
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    print_lost++;
    QF_CRIT_EXIT();
}

uint32_t console_print_lost(void)
{
    return print_lost;
}

void console_reply(const char *buf, size_t len)
{
    while (len > 0U) {
        const size_t n = board_console_tx_put(buf, len);
        buf += n;
        len -= n;
        if (len > 0U) {
            board_console_tx_wait();
        }
    }
}

static size_t cut(const char *line)
{
    const size_t n = strlen(line);
    return n > CONSOLE_PRINT_MAX ? CONSOLE_PRINT_MAX : n;
}

static QEvt const next_evt = QEVT_INITIALIZER(PRINT_NEXT_SIG);

bool console_print_to(const char *line, QActive *notify)
{
    const size_t n = cut(line);
    if (!running) {
        /* Host tests and anything before the AO runs: straight to the board,
         * and the credit at once. */
        console_reply(line, n);
        console_reply("\r\n", 2U);
        if (notify != NULL) {
            QACTIVE_POST(notify, &next_evt, (void *)0);
        }
        return true;
    }
    /* A line with a credit that finds no room is sent again by its sender
     * (console_print_to returns false): it is not lost, so not counted. */
    PrintEvt *e = Q_NEW_X(PrintEvt, PRINT_POOL_MARGIN, PRINT_SIG);
    if (e == NULL) {
        if (notify == NULL) {
            lost_one();
        }
        return false;
    }
    memcpy(e->text, line, n);
    e->len = (uint8_t)n;
    e->notify = notify;
    /* On failure QP recycles the event itself. */
    if (!QACTIVE_POST_X(AO_Console, &e->super, PRINT_QUEUE_MARGIN, NULL)) {
        if (notify == NULL) {
            lost_one();
        }
        return false;
    }
    return true;
}

void console_print(const char *line)
{
    (void)console_print_to(line, NULL);
}

void console_start(const console_hooks_t *hooks)
{
    start_hooks = hooks;
    if (!running) {
        l_console.hooks = hooks;
        hooks->start();
        return;
    }
    QACTIVE_POST(AO_Console, &start_evt, NULL);
}

/* ------------------------------------------------------------ actions */

static bool fits(size_t len)
{
    return board_console_tx_room() >= len + 2U;
}

static void put_line(PrintEvt const *p)
{
    char buf[CONSOLE_PRINT_MAX + 2U];
    memcpy(buf, p->text, p->len);
    buf[p->len] = '\r';
    buf[p->len + 1U] = '\n';
    (void)board_console_tx_put(buf, (size_t)p->len + 2U);
}

/* One deferred PRINT back to the front of the queue, if the longest line fits. */
static void recall_next(Console * const me)
{
    if (!me->recalling && fits(CONSOLE_PRINT_MAX) && QActive_recall(&me->super, &me->deferred)) {
        me->recalling = true;
    }
}

/* The sender of a line with a credit may send the next one. */
static void credit(PrintEvt const *p)
{
    if (p->notify != NULL) {
        QACTIVE_POST(p->notify, &next_evt, (void *)0);
    }
}

/* Older deferred lines go first: a new line waits behind them. */
static void take_print(Console * const me, PrintEvt const *p)
{
    const bool recalled = me->recalling;
    me->recalling = false;
    if ((recalled || QEQueue_isEmpty(&me->deferred)) && fits(p->len)) {
        put_line(p);
        credit(p);
        recall_next(me);
    } else if (!QActive_defer(&me->super, &me->deferred, &p->super)) {
        lost_one();
        credit(p); /* lost, but the sender must not wait for it forever */
    }
}

static void take_event(Console * const me, QEvt const * const e)
{
    if (me->hooks != NULL && me->hooks->event != NULL) {
        me->hooks->event(e);
    }
}

static void take_line(Console * const me, QEvt const * const e)
{
    const board_line_evt_t *l = (const board_line_evt_t *)e;
    if (me->hooks != NULL) {
        me->hooks->line(l->text, l->too_long);
    }
}

static void take_start(Console * const me)
{
    me->hooks = start_hooks;
    me->hooks->start();
    board_console_lines_to(&me->super, (QSignal)LINE_SIG);
}

/* ------------------------------------------------------------- states */

static QState Console_initial(Console * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    board_console_tx_done_to(&me->super, (QSignal)TX_DONE_SIG);
    running = true;
    return Q_TRAN(&Console_idle);
}

/* Nothing in the ring. Entry recalls the first deferred PRINT. */
static QState Console_idle(Console * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        recall_next(me);
        return Q_HANDLED();
    case PRINT_SIG:
        take_print(me, (PrintEvt const *)e);
        break;
    case LINE_SIG:
        take_line(me, e);
        break;
    case SNAP_DONE_SIG:
        take_event(me, e);
        break;
    case CONSOLE_START_SIG:
        take_start(me);
        break;
    case TX_DONE_SIG:
        return Q_HANDLED(); /* of a reply that ended before this state */
    default:
        return Q_SUPER(&QHsm_top);
    }
    return board_console_tx_busy() ? Q_TRAN(&Console_sending) : Q_HANDLED();
}

/* The interrupt is sending. Lines still go into the ring while there is room. */
static QState Console_sending(Console * const me, QEvt const * const e)
{
    switch (e->sig) {
    case PRINT_SIG:
        take_print(me, (PrintEvt const *)e);
        return Q_HANDLED();
    case LINE_SIG:
        take_line(me, e);
        return Q_HANDLED();
    case SNAP_DONE_SIG:
        take_event(me, e);
        return Q_HANDLED();
    case CONSOLE_START_SIG:
        take_start(me);
        return Q_HANDLED();
    case TX_DONE_SIG:
        /* A reply may have refilled the ring after the interrupt posted this. */
        return board_console_tx_busy() ? Q_HANDLED() : Q_TRAN(&Console_idle);
    default:
        return Q_SUPER(&QHsm_top);
    }
}
