/*
 * Journal AO: idle, busy (erasing, programming) and retry (docs/qp-design.md).
 */
#include "journal_ao.h"

#include "board.h"
#include "signals.h"

/* A record leaves free events and queue entries to the samples, which are
 * published without a margin. */
#define LOG_POOL_MARGIN  2U
#define LOG_QUEUE_MARGIN 2U

typedef struct {
    QActive super;
    QTimeEvt poll;  /* one-shot: the running erase or program, again */
    QTimeEvt retry; /* one-shot: the flash failed, try again */
    journal_t *j;
    const journal_meter_t *meter;
    const uint8_t *frame; /* the frame a queued record reads, NULL if none */
} Journal;

static Journal l_journal;

QActive * const AO_Journal = &l_journal.super;

static volatile bool frame_busy;
static volatile uint32_t requests_lost;

static QState Journal_initial(Journal * const me, void const * const par);
static QState Journal_idle(Journal * const me, QEvt const * const e);
static QState Journal_busy(Journal * const me, QEvt const * const e);
static QState Journal_erasing(Journal * const me, QEvt const * const e);
static QState Journal_programming(Journal * const me, QEvt const * const e);
static QState Journal_retry(Journal * const me, QEvt const * const e);

void Journal_ctor(journal_t *j, const journal_meter_t *meter)
{
    Journal * const me = &l_journal;
    QActive_ctor(&me->super, Q_STATE_CAST(&Journal_initial));
    QTimeEvt_ctorX(&me->poll, &me->super, JOURNAL_POLL_SIG, 0U);
    QTimeEvt_ctorX(&me->retry, &me->super, JOURNAL_RETRY_SIG, 0U);
    me->j = j;
    me->meter = meter;
    me->frame = NULL;
    frame_busy = false;
    requests_lost = 0U;
}

/* ---------------------------------------------------------------- clients */
static void lost_one(void)
{
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    requests_lost++;
    QF_CRIT_EXIT();
}

static bool send(const event_t *e, const uint8_t *image, size_t len)
{
    LogReqEvt *r = Q_NEW_X(LogReqEvt, LOG_POOL_MARGIN, LOG_REQ_SIG);
    if (r == NULL) {
        lost_one();
        return false;
    }
    r->event = *e;
    r->image = image;
    r->len = (uint32_t)len;
    /* On failure QP recycles the event itself. */
    if (!QACTIVE_POST_X(AO_Journal, &r->super, LOG_QUEUE_MARGIN, NULL)) {
        lost_one();
        return false;
    }
    return true;
}

bool journal_log(const event_t *e)
{
    return send(e, NULL, 0U);
}

bool journal_store(const event_t *e, const uint8_t *image, size_t len)
{
    if (image == NULL) {
        return send(e, NULL, 0U);
    }
    frame_busy = true; /* before the post: the Journal may run at once */
    const bool sent = send(e, image, len);
    if (!sent) {
        frame_busy = false;
    }
    return sent;
}

bool journal_frame_busy(void)
{
    return frame_busy;
}

uint32_t journal_requests_lost(void)
{
    return requests_lost;
}

/* ---------------------------------------------------------------- actions */
/* The frame is free again once no queued record reads it. */
static void release_frame(Journal * const me)
{
    if (me->frame != NULL && !journal_uses(me->j, me->frame)) {
        me->frame = NULL;
        frame_busy = false;
    }
}

/* Into the queue of journal.c (JOURNAL_PENDING records); a full queue drops
 * the record and counts it, as in LR4. */
static void take(Journal * const me, LogReqEvt const * const r)
{
    const bool added = journal_add(me->j, &r->event, r->image, r->len);
    if (added && r->image != NULL) {
        me->frame = r->image;
    }
    if (!added && r->image != NULL) {
        frame_busy = false;
    }
}

/* One flash step: start an erase or a program, or poll the running one. */
static void step(Journal * const me)
{
    const uint64_t start_us = board_micros();
    me->meter->lock(me->meter->ctx);
    const bool worked = journal_task(me->j);
    me->meter->unlock(me->meter->ctx);
    if (worked) {
        me->meter->ran(me->meter->ctx, start_us, (uint32_t)(board_micros() - start_us));
    }
    release_frame(me);
}

/* Where busy goes after a step: retry after an error, idle when all is
 * written and the spare slot erased, else the kind of the running step. */
static QState after_step(Journal * const me)
{
    if (me->j->backing_off) {
        return Q_TRAN(&Journal_retry);
    }
    if (journal_idle(me->j) || !me->j->ok) {
        return Q_TRAN(&Journal_idle);
    }
    QTimeEvt_armX(&me->poll, board_ms_to_ticks(JOURNAL_POLL_MS), 0U);
    return me->j->state == JOURNAL_ERASE ? Q_TRAN(&Journal_erasing)
                                         : Q_TRAN(&Journal_programming);
}

/* ----------------------------------------------------------------- states */
static QState Journal_initial(Journal * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    (void)me;
    return Q_TRAN(&Journal_idle);
}

static QState Journal_idle(Journal * const me, QEvt const * const e)
{
    switch (e->sig) {
    case LOG_REQ_SIG:
        take(me, Q_EVT_CAST(LogReqEvt));
        step(me);
        return after_step(me);
    default:
        return Q_SUPER(&QHsm_top);
    }
}

/* The flash works. Every POLL is one step; the step decides which substate
 * follows. A record that comes meanwhile joins the queue. */
static QState Journal_busy(Journal * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->poll);
        return Q_HANDLED();
    case JOURNAL_POLL_SIG:
        step(me);
        return after_step(me);
    case LOG_REQ_SIG:
        take(me, Q_EVT_CAST(LogReqEvt));
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

/* A sector of the next slot is being erased (the slot after a record is kept
 * erased, so this follows every record). */
static QState Journal_erasing(Journal * const me, QEvt const * const e)
{
    (void)me;
    (void)e;
    return Q_SUPER(&Journal_busy);
}

/* A page of the picture or the header of the record is being programmed. */
static QState Journal_programming(Journal * const me, QEvt const * const e)
{
    (void)me;
    (void)e;
    return Q_SUPER(&Journal_busy);
}

/* The flash failed: journal.c keeps the record and erases the slot again;
 * nothing is tried for JOURNAL_RETRY_MS. */
static QState Journal_retry(Journal * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        QTimeEvt_armX(&me->retry, board_ms_to_ticks(JOURNAL_RETRY_MS), 0U);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->retry);
        return Q_HANDLED();
    case JOURNAL_RETRY_SIG:
        step(me);
        return after_step(me);
    case LOG_REQ_SIG:
        take(me, Q_EVT_CAST(LogReqEvt));
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}
