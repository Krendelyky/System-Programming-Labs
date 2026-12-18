/*
 * Heartbeat AO (LR5) on the host: QP/C with its POSIX-QV port, driven by the
 * harness (fakes/qp_harness.c), one tick of the kernel at a time.
 */
#include "fake_board.h"
#include "heartbeat.h"
#include "qp_harness.h"
#include "signals.h"
#include "unity.h"

static int led(void)
{
    return fake_board_led.level;
}

void setUp(void)
{
    fake_board_reset();
    qp_harness_reset();
    Heartbeat_ctor(board_status_led());
    qp_harness_start(AO_Heartbeat, 1U, 4U);
}

void tearDown(void)
{
}

static void test_led_follows_the_tick(void)
{
    TEST_ASSERT_EQUAL_INT(0, led()); /* starts in off */
    qp_harness_tick(HEARTBEAT_HALF_PERIOD_MS - 1U);
    TEST_ASSERT_EQUAL_INT(0, led());
    qp_harness_tick(1);
    TEST_ASSERT_EQUAL_INT(1, led()); /* off -> on */
    qp_harness_tick(HEARTBEAT_HALF_PERIOD_MS);
    TEST_ASSERT_EQUAL_INT(0, led()); /* on -> off */
    qp_harness_tick(HEARTBEAT_HALF_PERIOD_MS);
    TEST_ASSERT_EQUAL_INT(1, led());
}

/* Starved for seconds (found on the stand: FATAL qp qf_port:630): a one-shot
 * time event leaves one TICK in the queue, not one per half period. */
static void test_starved_heartbeat_keeps_one_tick_queued(void)
{
    for (unsigned i = 0; i < 10U * HEARTBEAT_HALF_PERIOD_MS; i++) {
        fake_board_clock.now_ms++;
        QTIMEEVT_TICK_X(0U, (void *)0); /* nothing dispatched */
    }
    TEST_ASSERT_EQUAL_UINT16(1, QEQueue_getUse(&AO_Heartbeat->eQueue));
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_INT(1, led());
}

/* A signal the AO does not know is ignored by both states. */
static void test_unknown_signal_is_ignored(void)
{
    static const QEvt other = QEVT_INITIALIZER(MAX_SIG);
    QACTIVE_POST(AO_Heartbeat, &other, (void *)0);
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_INT(0, led());
    qp_harness_tick(HEARTBEAT_HALF_PERIOD_MS);
    QACTIVE_POST(AO_Heartbeat, &other, (void *)0);
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_INT(1, led());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_led_follows_the_tick);
    RUN_TEST(test_starved_heartbeat_keeps_one_tick_queued);
    RUN_TEST(test_unknown_signal_is_ignored);
    return UNITY_END();
}
