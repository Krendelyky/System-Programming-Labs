#include <string.h>

#include "fake_clock.h"
#include "sched.h"
#include "unity.h"

static fake_clock_t clk;
static unsigned ran_a, ran_poll;
static sched_task_t tasks[2];
static sched_t sched;
static uint64_t extra_us;      /* time spent inside tasks */
static uint32_t cost_us;       /* what one run of task "a" takes */

static uint64_t micros(void)
{
    return (uint64_t)clk.now_ms * 1000U + extra_us;
}

static bool count(void *ctx)
{
    (*(unsigned *)ctx)++;
    if (ctx == &ran_a) {
        extra_us += cost_us;
        return true;
    }
    return false; /* the polling task finds nothing to do */
}

void setUp(void)
{
    fake_clock_init(&clk);
    ran_a = ran_poll = 0;
    extra_us = 0;
    cost_us = 0;
    tasks[0] = (sched_task_t){ .name = "a", .period_ms = 10, .run = count, .ctx = &ran_a };
    tasks[1] = (sched_task_t){ .name = "poll", .run = count, .ctx = &ran_poll };
    sched_init(&sched, tasks, 2, &clk.clock, micros);
}

void tearDown(void) {}

/* The setUp entries are in group 0, as one OS task would run them. */
static void pass_at(uint32_t ms)
{
    clk.now_ms = ms;
    (void)sched_run_group(&sched, 0U);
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
    sched_init(&sched, tasks, 2, &clk.clock, micros);
    (void)sched_run_group(&sched, 0U);
    pass_at(4); /* 9 ms later, across the wrap */
    TEST_ASSERT_EQUAL(1, ran_a);
    pass_at(5);
    TEST_ASSERT_EQUAL(2, ran_a);
    TEST_ASSERT_EQUAL_UINT32(0, tasks[0].missed);
}

static void test_task_time_and_jitter(void)
{
    cost_us = 200;
    pass_at(0);
    cost_us = 600;
    pass_at(13); /* 3 ms late */
    TEST_ASSERT_EQUAL_UINT32(2, tasks[0].time.count);
    TEST_ASSERT_EQUAL_UINT32(200, tasks[0].time.min_us);
    TEST_ASSERT_EQUAL_UINT32(600, tasks[0].time.max_us);
    TEST_ASSERT_EQUAL_UINT32(400, perf_avg_us(&tasks[0].time));
    /* interval = 13000 - 200 us of the first run left in the fake time + 200 */
    TEST_ASSERT_EQUAL_UINT32(3200, tasks[0].jitter_max_us);
    TEST_ASSERT_EQUAL_UINT32(0, tasks[1].time.count); /* did no work */
}

/* 2 ms of work every 10 ms is 20 % load; idle polling does not count. */
static void test_load_of_one_window(void)
{
    cost_us = 2000;
    for (uint32_t t = 0; t <= 1000; t += 10) {
        extra_us = 0;
        pass_at(t);
    }
    TEST_ASSERT_UINT32_WITHIN(1, 20, sched.load_pct);
    TEST_ASSERT_EQUAL_UINT32(sched.load_pct, sched.load_max_pct);
}

static char report[512];

static void collect(void *ctx, const char *line)
{
    (void)ctx;
    strcat(report, line);
    strcat(report, "\n");
}

static void test_report_and_reset(void)
{
    cost_us = 150;
    pass_at(0);
    report[0] = '\0';
    sched_report(&sched, collect, NULL);
    TEST_ASSERT_NOT_NULL(strstr(report, "STAT name=a n=1 min_us=150 avg_us=150 max_us=150 "
                                        "period_ms=10 jit_max_us=0 missed=0\n"));
    TEST_ASSERT_NOT_NULL(strstr(report, "STAT name=poll n=0 min_us=0 avg_us=0 max_us=0"));
    TEST_ASSERT_NULL(strstr(report, "name=loop")); /* LR4: no loop any more */
    TEST_ASSERT_NOT_NULL(strstr(report, "LOAD pct=0 max_pct=0\n"));
    sched_reset_stats(&sched);
    TEST_ASSERT_EQUAL_UINT32(0, tasks[0].time.count);
}

/* LR4: an entry of another group is left to its OS task, with the same statistics. */
static void test_group_runs_apart(void)
{
    TEST_ASSERT_TRUE(sched_set_group(tasks, 2, "a", 1));
    TEST_ASSERT_FALSE(sched_set_group(tasks, 2, "none", 1));
    pass_at(0);
    TEST_ASSERT_EQUAL(0, ran_a);
    TEST_ASSERT_EQUAL(1, ran_poll);
    cost_us = 300;
    TEST_ASSERT_TRUE(sched_run_group(&sched, 1));
    TEST_ASSERT_EQUAL(1, ran_a);
    TEST_ASSERT_EQUAL(1, ran_poll);
    TEST_ASSERT_FALSE(sched_run_group(&sched, 1)); /* not due again before 10 ms */
    clk.now_ms = 10;
    sched_run_all(&sched); /* the host tests: every group */
    TEST_ASSERT_EQUAL(2, ran_a);
    TEST_ASSERT_EQUAL(2, ran_poll);
    TEST_ASSERT_EQUAL_UINT32(2, tasks[0].time.count);
    TEST_ASSERT_EQUAL_UINT32(300, tasks[0].time.max_us);
    TEST_ASSERT_EQUAL_UINT32(0, tasks[0].missed);
}

/* LR4: with kernel time LOAD is what the idle task did not get, and a
 * run costs the CPU time of its task, not the wall time with preemptions. */
static uint64_t idle_total_us, cpu_total_us;

static uint64_t idle_us(void)
{
    return idle_total_us;
}

static uint64_t cpu_us(void)
{
    return cpu_total_us;
}

static bool preempted(void *ctx)
{
    (void)ctx;
    extra_us += 5000;     /* 5 ms of wall time... */
    cpu_total_us += 1000; /* ...of which 1 ms was this task */
    return true;
}

static void test_kernel_time_for_load_and_runs(void)
{
    idle_total_us = cpu_total_us = 0;
    tasks[0].run = preempted;
    tasks[0].group = 1;
    sched_use_kernel_time(&sched, cpu_us, idle_us);
    clk.now_ms = 0;
    TEST_ASSERT_TRUE(sched_run_group(&sched, 1));
    TEST_ASSERT_EQUAL_UINT32(1000, tasks[0].time.max_us);
    idle_total_us = 250000; /* a quarter of the window idle */
    clk.now_ms = 1000;
    extra_us = 0;
    (void)sched_run_group(&sched, 1);
    TEST_ASSERT_EQUAL_UINT32(75, sched.load_pct);
}

/* LR5: a row without a run only carries the measurements of an AO: it is
 * never run, its statistics stay as the AO notes them. */
static void test_a_row_without_a_run_is_not_run(void)
{
    tasks[1].run = NULL;
    pass_at(0);
    pass_at(20);
    TEST_ASSERT_EQUAL_UINT(0, ran_poll);
    TEST_ASSERT_EQUAL_UINT32(0, tasks[1].runs);
    TEST_ASSERT_EQUAL_UINT(2, ran_a);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_periodic_task_runs_once_per_period);
    RUN_TEST(test_late_run_keeps_the_phase);
    RUN_TEST(test_missed_periods_are_counted_not_replayed);
    RUN_TEST(test_clock_wraparound);
    RUN_TEST(test_task_time_and_jitter);
    RUN_TEST(test_load_of_one_window);
    RUN_TEST(test_report_and_reset);
    RUN_TEST(test_group_runs_apart);
    RUN_TEST(test_kernel_time_for_load_and_runs);
    RUN_TEST(test_a_row_without_a_run_is_not_run);
    return UNITY_END();
}
