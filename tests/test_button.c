#include "button.h"
#include "unity.h"

static button_t b;

void setUp(void)
{
    button_init(&b);
}

void tearDown(void) {}

/* Press: the interrupt accepts it, the Controller notes it once with its waiting time. */
static void test_press_is_noted_with_latency(void)
{
    TEST_ASSERT_TRUE(button_edge(&b, 1000000, true));
    TEST_ASSERT_EQUAL_UINT32(3500, button_note(&b, 1000000, 1003500));
    TEST_ASSERT_EQUAL_UINT32(1, b.presses);
    TEST_ASSERT_EQUAL_UINT32(1, b.handled);
    TEST_ASSERT_EQUAL_UINT32(3500, b.latency_max_us);
}

/* Contact bounce on press and on release gives one press only. */
static void test_bounce_is_one_press(void)
{
    TEST_ASSERT_TRUE(button_edge(&b, 1000000, true));
    TEST_ASSERT_FALSE(button_edge(&b, 1000300, false));
    TEST_ASSERT_FALSE(button_edge(&b, 1000600, true));
    TEST_ASSERT_FALSE(button_edge(&b, 1150000, false)); /* release after 150 ms */
    TEST_ASSERT_FALSE(button_edge(&b, 1150400, true));  /* release bounce: a falling edge too */
    TEST_ASSERT_FALSE(button_edge(&b, 1150700, false));
    TEST_ASSERT_EQUAL_UINT32(1, b.presses);
    TEST_ASSERT_EQUAL_UINT32(2, b.bounces);
}

/* After BUTTON_QUIET_US without edges the next press counts again. */
static void test_presses_apart_count_separately(void)
{
    TEST_ASSERT_TRUE(button_edge(&b, 1000000, true));
    TEST_ASSERT_FALSE(button_edge(&b, 1100000, false));
    TEST_ASSERT_TRUE(button_edge(&b, 1100000 + BUTTON_QUIET_US, true));
    TEST_ASSERT_EQUAL_UINT32(2, b.presses);
    TEST_ASSERT_EQUAL_UINT32(0, b.bounces);
}

/* The longest wait is kept. */
static void test_the_longest_wait_is_kept(void)
{
    (void)button_note(&b, 1000, 1500);
    (void)button_note(&b, 2000, 9000);
    (void)button_note(&b, 3000, 3100);
    TEST_ASSERT_EQUAL_UINT32(3, b.handled);
    TEST_ASSERT_EQUAL_UINT32(7000, b.latency_max_us);
}

/* A clock that reads earlier than the press (ms tick behind) gives 0, not a wrap. */
static void test_latency_never_negative(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, button_note(&b, 5000, 4000));
}

/* Waiting longer than 32 bits of microseconds saturates. */
static void test_latency_saturates(void)
{
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, button_note(&b, 1, 0x200000000ULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_press_is_noted_with_latency);
    RUN_TEST(test_bounce_is_one_press);
    RUN_TEST(test_presses_apart_count_separately);
    RUN_TEST(test_the_longest_wait_is_kept);
    RUN_TEST(test_latency_never_negative);
    RUN_TEST(test_latency_saturates);
    return UNITY_END();
}
