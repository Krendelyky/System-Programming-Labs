/*
 * LR5 step 9: QSTAT, how full the AO queues, the pools and the defer queues
 * have been. On the host the AO queue is the QEQueue of the POSIX port.
 */
#include <string.h>

#include "fake_board.h"
#include "qp_harness.h"
#include "qstat.h"
#include "signals.h"
#include "unity.h"

static QActive sink;
static const QEvt tick = QEVT_INITIALIZER(TX_DONE_SIG);
static char lines[512];

static QState Sink_idle(QActive * const me, QEvt const * const e)
{
    (void)me;
    (void)e;
    return Q_SUPER(&QHsm_top);
}

static QState Sink_initial(QActive * const me, void const * const par)
{
    (void)me;
    (void)par;
    return Q_TRAN(&Sink_idle);
}

static void keep(void *ctx, const char *line)
{
    (void)ctx;
    strncat(lines, line, sizeof lines - strlen(lines) - 3U);
    strcat(lines, "\n");
}

static const char *report(void)
{
    lines[0] = '\0';
    qstat_print(keep, NULL);
    return lines;
}

void setUp(void)
{
    fake_board_reset();
    qp_harness_reset();
    qstat_reset();
}

void tearDown(void) {}

/* First in this binary: the pool has not been used before. */
static void test_a_pool_reports_its_deepest_use(void)
{
    QEvt *e[5];
    for (unsigned i = 0; i < 5U; i++) {
        e[i] = Q_NEW(QEvt, TX_DONE_SIG);
    }
    for (unsigned i = 0; i < 5U; i++) {
        QF_gc(e[i]);
    }
    qstat_add_pool("small", 1U, 64U);
    TEST_ASSERT_EQUAL_STRING("QSTAT kind=pool name=small len=64 max_used=5 min_free=59\n",
                             report());
}

static void test_a_queue_reports_its_deepest_fill(void)
{
    QActive_ctor(&sink, Q_STATE_CAST(&Sink_initial));
    qp_harness_start(&sink, 1U, 4U);
    QACTIVE_POST(&sink, &tick, NULL);
    QACTIVE_POST(&sink, &tick, NULL);
    QACTIVE_POST(&sink, &tick, NULL);
    (void)qp_harness_run(); /* empty again: the deepest fill stays */
    qstat_add_queue("sink", &sink, 4U);
    TEST_ASSERT_EQUAL_STRING("QSTAT kind=queue name=sink len=4 max_used=3 min_free=1\n", report());
}

static void test_a_defer_queue_reports_its_deepest_fill(void)
{
    static QEQueue q;
    static QEvtPtr sto[3];
    QEQueue_init(&q, sto, Q_DIM(sto));
    (void)QEQueue_post(&q, &tick, QF_NO_MARGIN, 0U);
    (void)QEQueue_post(&q, &tick, QF_NO_MARGIN, 0U);
    qstat_add_defer("console", &q);
    /* The ring of 3 and the front entry. */
    TEST_ASSERT_EQUAL_STRING("QSTAT kind=defer name=console len=4 max_used=2 min_free=2\n",
                             report());
}

static void test_the_lines_follow_the_order_of_the_entries(void)
{
    static QEQueue a, b;
    static QEvtPtr sto_a[1], sto_b[1];
    QEQueue_init(&a, sto_a, 1U);
    QEQueue_init(&b, sto_b, 1U);
    qstat_add_defer("a", &a);
    qstat_add_defer("b", &b);
    TEST_ASSERT_EQUAL_STRING("QSTAT kind=defer name=a len=2 max_used=0 min_free=2\n"
                             "QSTAT kind=defer name=b len=2 max_used=0 min_free=2\n",
                             report());
}

static void test_no_entries_print_nothing(void)
{
    TEST_ASSERT_EQUAL_STRING("", report());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_pool_reports_its_deepest_use);
    RUN_TEST(test_a_queue_reports_its_deepest_fill);
    RUN_TEST(test_a_defer_queue_reports_its_deepest_fill);
    RUN_TEST(test_the_lines_follow_the_order_of_the_entries);
    RUN_TEST(test_no_entries_print_nothing);
    return UNITY_END();
}
