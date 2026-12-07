#include "button.h"
#include "unity.h"

static button_t b;

void setUp(void)
{
    button_init(&b);
}

void tearDown(void) {}

/* Press: the interrupt stamps it, the loop takes it once with its waiting time. */
static void test_press_is_taken_once_with_latency(void)
{
    uint64_t t = 0;
    uint32_t latency = 0;
    TEST_ASSERT_FALSE(button_take(&b, 100, &t, &latency));
    button_edge(&b, 1000000, true);
    TEST_ASSERT_TRUE(button_take(&b, 1003500, &t, &latency));
    TEST_ASSERT_EQUAL_UINT64(1000000, t);
    TEST_ASSERT_EQUAL_UINT32(3500, latency);
    TEST_ASSERT_FALSE(button_take(&b, 1004000, &t, &latency));
    TEST_ASSERT_EQUAL_UINT32(1, b.presses);
    TEST_ASSERT_EQUAL_UINT32(1, b.handled);
    TEST_ASSERT_EQUAL_UINT32(3500, b.latency_max_us);
}

/* Contact bounce on press and on release gives one press only. */
static void test_bounce_is_one_press(void)
{
    button_edge(&b, 1000000, true);
    button_edge(&b, 1000300, false);
    button_edge(&b, 1000600, true);
    button_edge(&b, 1150000, false); /* release after 150 ms */
    button_edge(&b, 1150400, true);  /* release bounce: a falling edge too */
    button_edge(&b, 1150700, false);
    TEST_ASSERT_EQUAL_UINT32(1, b.presses);
    TEST_ASSERT_EQUAL_UINT32(2, b.bounces);
}

/* After BUTTON_QUIET_US without edges the next press counts again. */
static void test_presses_apart_count_separately(void)
{
    uint64_t t;
    uint32_t latency;
    button_edge(&b, 1000000, true);
    button_edge(&b, 1100000, false);
    TEST_ASSERT_TRUE(button_take(&b, 1100000, &t, &latency));
    button_edge(&b, 1100000 + BUTTON_QUIET_US, true);
    TEST_ASSERT_TRUE(button_take(&b, 1200000, &t, &latency));
    TEST_ASSERT_EQUAL_UINT64(1150000, t);
    TEST_ASSERT_EQUAL_UINT32(2, b.presses);
    TEST_ASSERT_EQUAL_UINT32(0, b.bounces);
}

/* A busy loop: presses while one is waiting are counted as lost, the first is kept. */
static void test_presses_while_busy_are_lost(void)
{
    for (uint64_t i = 0; i < 5; i++) {
        button_edge(&b, 1000000 + i * 200000, true);
        button_edge(&b, 1100000 + i * 200000, false);
    }
    uint64_t t;
    uint32_t latency;
    TEST_ASSERT_TRUE(button_take(&b, 2000000, &t, &latency));
    TEST_ASSERT_EQUAL_UINT64(1000000, t);
    TEST_ASSERT_EQUAL_UINT32(1000000, latency);
    TEST_ASSERT_EQUAL_UINT32(5, b.presses);
    TEST_ASSERT_EQUAL_UINT32(4, b.lost);
    TEST_ASSERT_EQUAL_UINT32(1, b.handled);
    TEST_ASSERT_EQUAL_UINT32(b.presses, b.handled + b.lost);
}

/* A clock that reads earlier than the press (ms tick behind) gives 0, not a wrap. */
static void test_latency_never_negative(void)
{
    uint64_t t;
    uint32_t latency = 1;
    button_edge(&b, 5000, true);
    TEST_ASSERT_TRUE(button_take(&b, 4000, &t, &latency));
    TEST_ASSERT_EQUAL_UINT32(0, latency);
}

/* Waiting longer than 32 bits of microseconds saturates. */
static void test_latency_saturates(void)
{
    uint64_t t;
    uint32_t latency = 0;
    button_edge(&b, 1, true);
    TEST_ASSERT_TRUE(button_take(&b, 0x200000000ULL, &t, &latency));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, latency);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_press_is_taken_once_with_latency);
    RUN_TEST(test_bounce_is_one_press);
    RUN_TEST(test_presses_apart_count_separately);
    RUN_TEST(test_presses_while_busy_are_lost);
    RUN_TEST(test_latency_never_negative);
    RUN_TEST(test_latency_saturates);
    return UNITY_END();
}
