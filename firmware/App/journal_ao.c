/*
 * Journal AO: opening, idle, busy (erasing, programming), retry and answering
 * (docs/qp-design.md).
 */
#include "journal_ao.h"

#include <stdio.h>

#include "board.h"
#include "experiments.h"
#include "console.h"
#include "signals.h"

/* A record leaves free events and queue entries to the samples, which are
 * published without a margin. */
#define LOG_POOL_MARGIN  2U
#define LOG_QUEUE_MARGIN 2U

typedef struct {
    QActive super;
    QTimeEvt poll;   /* one-shot: the running erase or program, again */
    QTimeEvt retry;  /* one-shot: the flash failed, try again */
    QTimeEvt resend; /* one-shot: a reply line found no room, again */
    QEQueue deferred; /* commands that wait while the flash works */
    QEvtPtr deferred_sto[JOURNAL_DEFER_LEN];
    journal_t *j;
    const journal_meter_t *meter;
    const journal_startup_t *startup;
    const uint8_t *frame; /* the frame a queued record reads, NULL if none */
    QActive *frame_owner; /* gets STORE_DONE once that record is written */
    flash_cmd_t cmd;      /* the command being answered */
    char line[FLASH_CMD_LINE_MAX];
    bool line_ready;      /* line is made and not yet taken by the Console */
} Journal;

static Journal l_journal;

QActive * const AO_Journal = &l_journal.super;

QEQueue const *journal_deferred(void)
{
    return &l_journal.deferred;
}

static volatile uint32_t requests_lost;
static volatile uint32_t commands_dropped;

static QState Journal_initial(Journal * const me, void const * const par);
static QState Journal_opening(Journal * const me, QEvt const * const e);
static QState Journal_idle(Journal * const me, QEvt const * const e);
static QState Journal_busy(Journal * const me, QEvt const * const e);
static QState Journal_erasing(Journal * const me, QEvt const * const e);
static QState Journal_programming(Journal * const me, QEvt const * const e);
static QState Journal_retry(Journal * const me, QEvt const * const e);
static QState Journal_answering(Journal * const me, QEvt const * const e);

void Journal_ctor(journal_t *j, const journal_meter_t *meter, const journal_startup_t *startup)
{
    Journal * const me = &l_journal;
    QActive_ctor(&me->super, Q_STATE_CAST(&Journal_initial));
    QTimeEvt_ctorX(&me->poll, &me->super, JOURNAL_POLL_SIG, 0U);
    QTimeEvt_ctorX(&me->retry, &me->super, JOURNAL_RETRY_SIG, 0U);
    QTimeEvt_ctorX(&me->resend, &me->super, JOURNAL_RESEND_SIG, 0U);
    QEQueue_init(&me->deferred, me->deferred_sto, Q_DIM(me->deferred_sto));
    me->j = j;
    me->meter = meter;
    me->startup = startup;
    me->frame = NULL;
    me->frame_owner = (QActive *)0;
    me->line_ready = false;
    requests_lost = 0U;
    commands_dropped = 0U;
}

/* ---------------------------------------------------------------- clients */
static void lost_one(void)
{
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    requests_lost++;
    QF_CRIT_EXIT();
}

static bool send(const event_t *e, const uint8_t *image, size_t len, QActive *reply_to)
{
    LogReqEvt *r = Q_NEW_X(LogReqEvt, LOG_POOL_MARGIN, LOG_REQ_SIG);
    if (r == NULL) {
        lost_one();
        return false;
    }
    r->event = *e;
    r->image = image;
    r->len = (uint32_t)len;
    r->reply_to = reply_to;
    /* On failure QP recycles the event itself. */
    if (!QACTIVE_POST_X(AO_Journal, &r->super, LOG_QUEUE_MARGIN, NULL)) {
        lost_one();
        return false;
    }
    return true;
}

bool journal_log(const event_t *e)
{
    return send(e, NULL, 0U, (QActive *)0);
}

bool journal_store(const event_t *e, const uint8_t *image, size_t len, QActive *owner)
{
    return send(e, image, image != NULL ? len : 0U, image != NULL ? owner : (QActive *)0);
}

/* A command that never reached the Journal (no event, full queue). */
static void command_lost(void)
{
    QF_CRIT_STAT
    QF_CRIT_ENTRY();
    commands_dropped++;
    QF_CRIT_EXIT();
}

bool journal_command(flash_cmd_op_t op, const char *arg)
{
    if (l_journal.super.prio == 0U) {
        /* The Journal does not run (host tests): the caller owns the flash. */
        flash_cmd_t c;
        char line[FLASH_CMD_LINE_MAX];
        flash_cmd_begin(&c, op, arg);
        while (flash_cmd_next(&c, line, sizeof line)) {
            console_print(line);
        }
        return true;
    }
    FlashReqEvt *r = Q_NEW_X(FlashReqEvt, 1U, FLASH_REQ_SIG);
    if (r == NULL) {
        command_lost();
        return false;
    }
    r->op = (uint8_t)op;
    (void)snprintf(r->arg, sizeof r->arg, "%s", arg != NULL ? arg : "");
    if (!QACTIVE_POST_X(AO_Journal, &r->super, 1U, NULL)) {
        command_lost();
        return false;
    }
    return true;
}

uint32_t journal_commands_dropped(void)
{
    return commands_dropped;
}

uint32_t journal_requests_lost(void)
{
    return requests_lost;
}

/* ---------------------------------------------------------------- actions */
/* The frame goes back to its owner once no queued record reads it. */
static void give_back(Journal * const me, QActive *owner)
{
    static QEvt const done = QEVT_INITIALIZER(STORE_DONE_SIG);
    Q_UNUSED_PAR(me); /* the sender matters only with the Q_SPY trace */
    if (owner != (QActive *)0) {
        QACTIVE_POST(owner, &done, &me->super);
    }
}

static void release_frame(Journal * const me)
{
    if (me->frame != NULL && !journal_uses(me->j, me->frame)) {
        me->frame = NULL;
        give_back(me, me->frame_owner);
        me->frame_owner = (QActive *)0;
    }
}

/* Into the queue of journal.c (JOURNAL_PENDING records); a full queue drops
 * the record and counts it, as in LR4, and a dropped frame goes back at once.
 * An INCIDENT is recorded here only if it is no incident (a sensor lost or
 * back): the Camera records an incident with its picture. True if a record
 * was queued. */
#if defined(EXPERIMENT)
static void record_began(Journal * const me);
#endif

static bool take(Journal * const me, QEvt const * const e)
{
    if (e->sig == INCIDENT_SIG) {
        const event_t *ev = &Q_EVT_CAST(IncidentEvt)->event;
        if (event_is_incident(ev->type) || !journal_add(me->j, ev, NULL, 0U)) {
            return false;
        }
#if defined(EXPERIMENT)
        record_began(me);
#endif
        return true;
    }
    LogReqEvt const * const r = Q_EVT_CAST(LogReqEvt);
    const bool added = journal_add(me->j, &r->event, r->image, r->len);
#if defined(EXPERIMENT)
    if (added) {
        record_began(me);
    }
#endif
    if (r->image != NULL) {
        if (added) {
            me->frame = r->image;
            me->frame_owner = r->reply_to;
        } else {
            give_back(me, r->reply_to);
        }
    }
    return added;
}

/* One flash step: start an erase or a program, or poll the running one. */
#if defined(EXPERIMENT)
/* 9.3.2: from the record that found the queue empty to the end of its write
 * (LOG_REQ to "LOG_DONE"), one line per record in the experiment builds. */
static uint64_t record_from_us;

static void record_began(Journal * const me)
{
    if (me->j->count == 1U) {
        record_from_us = board_micros();
    }
}

static void record_ended(Journal * const me, uint32_t written_before)
{
    if (me->j->written == written_before) {
        return;
    }
    char line[64];
    (void)snprintf(line, sizeof line, "EXP,%s,record_us=%lu", EXPERIMENT,
                   (unsigned long)(board_micros() - record_from_us));
    console_print(line);
    record_from_us = board_micros(); /* the next one, if queued, starts now */
}
#endif

static void step(Journal * const me)
{
    const uint64_t start_us = board_micros();
#if defined(EXPERIMENT)
    const uint32_t written_before = me->j->written;
#endif
    const bool worked = journal_task(me->j);
#if defined(EXPERIMENT)
    record_ended(me, written_before);
#endif
    if (worked) {
        me->meter->ran(me->meter->ctx, start_us, (uint32_t)(board_micros() - start_us));
    }
    release_frame(me);
}

/* Where the Journal goes after a step: retry after an error, idle when all is
 * written and the spare slot erased, else the kind of the running step. */
static QState after_step(Journal * const me)
{
#if defined(EXP_BLOCK_JOURNAL)
    /* 9.3.2: the flash waited for in the handler, as the logger task of LR4
     * did; the queue of the Journal waits meanwhile. */
    while (!me->j->backing_off && me->j->ok && !journal_idle(me->j)) {
        exp_block_ms(JOURNAL_POLL_MS);
        step(me);
    }
#endif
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

/* The next line of the reply to the Console, with a credit. False when the
 * reply is over. A line that cannot be posted is tried again later. */
static bool send_line(Journal * const me)
{
    if (!me->line_ready) {
        me->line_ready = flash_cmd_next(&me->cmd, me->line, sizeof me->line);
        if (!me->line_ready) {
            return false;
        }
    }
    if (console_print_to(me->line, &me->super)) {
        me->line_ready = false;
    } else {
        QTimeEvt_armX(&me->resend, board_ms_to_ticks(JOURNAL_RESEND_MS), 0U);
    }
    return true;
}

/* A command from idle: its work now, then its reply line by line. */
static QState start_command(Journal * const me, FlashReqEvt const * const r)
{
    flash_cmd_begin(&me->cmd, (flash_cmd_op_t)r->op, r->arg);
    me->line_ready = false;
    return send_line(me) ? Q_TRAN(&Journal_answering) : Q_HANDLED();
}

/* A command waits while the flash works or a reply goes out; with the defer
 * queue full it is dropped and counted (COUNT journal_cmd_dropped), as the
 * console counts the bytes it cannot take (rx_lost). */
static void defer(Journal * const me, QEvt const * const e)
{
    if (!QActive_defer(&me->super, &me->deferred, e)) {
        commands_dropped++; /* only the Journal writes it */
        console_print("journal busy, command dropped");
    }
}

/* ----------------------------------------------------------------- states */
static QState Journal_initial(Journal * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    QActive_subscribe(&me->super, INCIDENT_SIG);
    return me->startup != NULL ? Q_TRAN(&Journal_opening) : Q_TRAN(&Journal_idle);
}

/* The start-up: one step that checks the flash, opens the journal (the boot
 * counter) and reads the settings, then JOURNAL_READY to who asked. The slot
 * after the newest record is erased right after, as the logger task of LR4
 * did at boot. */
static QState Journal_opening(Journal * const me, QEvt const * const e)
{
    switch (e->sig) {
    case JOURNAL_START_SIG: {
        ReadyEvt * const r = Q_NEW(ReadyEvt, JOURNAL_READY_SIG);
        selftest_count_t c = { 0U, 0U };
        r->boot = 0U;
        r->cfg = config_default();
        me->startup->open(me->startup->ctx, &c, &r->boot, &r->cfg);
        r->pass = (uint16_t)c.pass;
        r->fail = (uint16_t)c.fail;
        QACTIVE_POST(Q_EVT_CAST(StartEvt)->reply_to, &r->super, &me->super);
        if (journal_idle(me->j) || !me->j->ok) {
            return Q_TRAN(&Journal_idle);
        }
        step(me);
        return after_step(me);
    }
    case LOG_REQ_SIG:
    case INCIDENT_SIG:
        (void)take(me, e);
        return Q_HANDLED();
    case FLASH_REQ_SIG:
        defer(me, e);
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

/* Nothing to write. Entry takes back a command that waited. */
static QState Journal_idle(Journal * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        (void)QActive_recall(&me->super, &me->deferred);
        return Q_HANDLED();
    case LOG_REQ_SIG:
    case INCIDENT_SIG:
        if (!take(me, e)) {
            return Q_HANDLED();
        }
        step(me);
        return after_step(me);
    case FLASH_REQ_SIG:
        return start_command(me, Q_EVT_CAST(FlashReqEvt));
    default:
        return Q_SUPER(&QHsm_top);
    }
}

/* The flash works. Every POLL is one step; the step decides which substate
 * follows. A record that comes meanwhile joins the queue, a command waits. */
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
    case INCIDENT_SIG:
        (void)take(me, e);
        return Q_HANDLED();
    case FLASH_REQ_SIG:
        defer(me, e);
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
    case INCIDENT_SIG:
        (void)take(me, e);
        return Q_HANDLED();
    case FLASH_REQ_SIG:
        defer(me, e);
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

/* A console command prints its reply, one line per PRINT_NEXT (a dump is
 * ~600 lines). The flash rests meanwhile: records join the queue, and the
 * writing goes on once the reply is out. */
static QState Journal_answering(Journal * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->resend);
        return Q_HANDLED();
    case PRINT_NEXT_SIG:
    case JOURNAL_RESEND_SIG:
        if (send_line(me)) {
            return Q_HANDLED();
        }
        if (journal_idle(me->j) || !me->j->ok) {
            return Q_TRAN(&Journal_idle);
        }
        step(me);
        return after_step(me);
    case LOG_REQ_SIG:
    case INCIDENT_SIG:
        (void)take(me, e);
        return Q_HANDLED();
    case FLASH_REQ_SIG:
        defer(me, e);
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}
