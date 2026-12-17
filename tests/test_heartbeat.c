/*
 * Heartbeat AO (LR5) on the host. QP/C is built with its POSIX-QV port; the
 * state machine is driven directly with QASM_INIT / QASM_DISPATCH, without
 * QF_run(), so every step is one RTC step under the control of the test.
 */
#include "unity.h"

#include "fake_board.h"
#include "heartbeat.h"
#include "signals.h"

static const QEvt tick = QEVT_INITIALIZER(HEARTBEAT_TICK_SIG);

static int led(void)
{
    return fake_board_led.level;
}

static void step(QEvt const *e)
{
    QASM_DISPATCH(&AO_Heartbeat->super, e, 0U);
}

void setUp(void)
{
    fake_board_reset();
}

void tearDown(void)
{
}

/* One test: the constructor arms the periodic time event in the initial
 * transition, and arming it twice is a broken QP contract (qf_time). */
static void test_led_follows_the_tick(void)
{
    QF_init();
    Heartbeat_ctor(board_status_led());
    QASM_INIT(&AO_Heartbeat->super, (void *)0, 0U);
    TEST_ASSERT_EQUAL_INT(0, led()); /* starts in off */

    step(&tick);
    TEST_ASSERT_EQUAL_INT(1, led()); /* off -> on */
    step(&tick);
    TEST_ASSERT_EQUAL_INT(0, led()); /* on -> off */
    step(&tick);
    TEST_ASSERT_EQUAL_INT(1, led());

    /* A signal the AO does not know is ignored by both states. */
    static const QEvt other = QEVT_INITIALIZER(MAX_SIG);
    step(&other);
    TEST_ASSERT_EQUAL_INT(1, led());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_led_follows_the_tick);
    return UNITY_END();
}
