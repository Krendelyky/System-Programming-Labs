#include "fake_clock.h"
#include "sched.h"
#include "unity.h"

static fake_clock_t clk;
static unsigned ran_a, ran_poll;
static sched_task_t tasks[2];
static sched_t sched;

static bool count(void *ctx)
{
    (*(unsigned *)ctx)++;
    return true;
}

void setUp(void)
{
    fake_clock_init(&clk);
    ran_a = ran_poll = 0;
    tasks[0] = (sched_task_t){ .name = "a", .period_ms = 10, .run = count, .ctx = &ran_a };
    tasks[1] = (sched_task_t){ .name = "poll", .run = count, .ctx = &ran_poll };
    sched_init(&sched, tasks, 2, &clk.clock);
}

void tearDown(void) {}

static void pass_at(uint32_t ms)
{
    clk.now_ms = ms;
    sched_pass(&sched);
}

static void test_periodic_task_runs_once_per_period(void)
{
    pass_at(0);
    pass_at(5);
    pass_at(9);
    TEST_ASSERT_EQUAL(1, ran_a);
    pass_at(10);
    TEST_ASSERT_EQUAL(2, ran_a);
    TEST_ASSERT_EQUAL(4, ran_poll);
    TEST_ASSERT_EQUAL_UINT32(0, tasks[0].missed);
}

/* A late run keeps the phase: the next one is at 20, not at 13 + 10. */
static void test_late_run_keeps_the_phase(void)
{
    pass_at(0);
    pass_at(13);
    pass_at(19);
    TEST_ASSERT_EQUAL(2, ran_a);
    pass_at(20);
    TEST_ASSERT_EQUAL(3, ran_a);
}

/* A long operation of 95 ms: one run afterwards, the lost periods are counted. */
static void test_missed_periods_are_counted_not_replayed(void)
{
    pass_at(0);
    pass_at(105);
    TEST_ASSERT_EQUAL(2, ran_a);
    TEST_ASSERT_EQUAL_UINT32(9, tasks[0].missed);
    pass_at(109);
    TEST_ASSERT_EQUAL(2, ran_a);
    pass_at(110);
    TEST_ASSERT_EQUAL(3, ran_a);
}

static void test_clock_wraparound(void)
{
    clk.now_ms = UINT32_MAX - 4U;
    sched_init(&sched, tasks, 2, &clk.clock);
    sched_pass(&sched);
    pass_at(4); /* 9 ms later, across the wrap */
    TEST_ASSERT_EQUAL(1, ran_a);
    pass_at(5);
    TEST_ASSERT_EQUAL(2, ran_a);
    TEST_ASSERT_EQUAL_UINT32(0, tasks[0].missed);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_periodic_task_runs_once_per_period);
    RUN_TEST(test_late_run_keeps_the_phase);
    RUN_TEST(test_missed_periods_are_counted_not_replayed);
    RUN_TEST(test_clock_wraparound);
    return UNITY_END();
}
