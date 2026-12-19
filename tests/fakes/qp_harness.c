#include "qp_harness.h"

#include <stdbool.h>

#include "fake_board.h"
#include "signals.h"
#include "unity.h"

#define HARNESS_MAX_AO 8U
#define HARNESS_QUEUE  32U

static QActive *started[HARNESS_MAX_AO];
static QEvtPtr queues[HARNESS_MAX_AO][HARNESS_QUEUE];
static size_t started_count;

/* One pool for every event the tests use; the block fits the largest event of
 * the product (a PrintEvt, when a test runs the Console AO). */
typedef struct {
    QEvt super;
    uint8_t data[128];
} harness_evt_t;

static QF_MPOOL_EL(harness_evt_t) pool[64];
static QSubscrList subscribers[MAX_PUB_SIG];

void qp_harness_reset(void)
{
    static bool pools;
    if (!pools) {
        QF_poolInit(pool, sizeof pool, sizeof pool[0]);
        pools = true;
    }
    for (size_t i = 0; i < started_count; i++) {
        /* Events left in a queue go back to the pool before the AO is dropped. */
        while (!QEQueue_isEmpty(&started[i]->eQueue)) {
            QF_gc(QEQueue_get(&started[i]->eQueue, 0U));
        }
        QActive_unregister_(started[i]);
    }
    started_count = 0;
    QF_init(); /* fresh time event lists */
    QActive_psInit(subscribers, Q_DIM(subscribers)); /* and no subscriptions */
}

void qp_harness_start(QActive *ao, uint8_t prio, size_t len)
{
    TEST_ASSERT_TRUE(started_count < HARNESS_MAX_AO);
    TEST_ASSERT_TRUE(len <= HARNESS_QUEUE);
    QActive_start(ao, prio, queues[started_count], len, (void *)0, 0U, (void *)0);
    started[started_count++] = ao;
}

/* The AO of the highest priority that has an event, or NULL. */
static QActive *next_ready(void)
{
    QActive *best = NULL;
    for (size_t i = 0; i < started_count; i++) {
        QActive *ao = started[i];
        if (!QEQueue_isEmpty(&ao->eQueue) && (best == NULL || ao->prio > best->prio)) {
            best = ao;
        }
    }
    return best;
}

size_t qp_harness_run(void)
{
    size_t n = 0;
    for (QActive *ao = next_ready(); ao != NULL; ao = next_ready()) {
        QEvt const *e = QEQueue_get(&ao->eQueue, 0U);
        QASM_DISPATCH(&ao->super, e, ao->prio);
        QF_gc(e);
        n++;
    }
    return n;
}

void qp_harness_tick(unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        fake_board_clock.now_ms++;
        QTIMEEVT_TICK_X(0U, (void *)0);
        (void)qp_harness_run();
    }
}
