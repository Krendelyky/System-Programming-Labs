/*
 * The host fake of os.h (LR4) behaves like the kernel where App/ relies on it:
 * FIFO order, a full queue refuses, a taken mutex is not taken twice, periods
 * do not drift. Without that the tests of the tasks would prove nothing.
 */
#include <string.h>

#include "fake_board.h"
#include "fake_os.h"
#include "unity.h"

void setUp(void)
{
    fake_board_reset();
}

void tearDown(void) {}

static void test_queue_is_fifo_and_refuses_when_full(void)
{
    os_queue_t q = os_queue_create(3, sizeof(int));
    for (int i = 1; i <= 3; i++) {
        TEST_ASSERT_TRUE(os_queue_send(q, &i, 0));
    }
    const int extra = 4;
    TEST_ASSERT_FALSE(os_queue_send(q, &extra, OS_WAIT_FOREVER));
    TEST_ASSERT_EQUAL(3, os_queue_waiting(q));
    int v = 0;
    TEST_ASSERT_TRUE(os_queue_peek(q, &v, 0));
    TEST_ASSERT_EQUAL(1, v);
    for (int i = 1; i <= 3; i++) {
        TEST_ASSERT_TRUE(os_queue_receive(q, &v, 0));
        TEST_ASSERT_EQUAL(i, v);
    }
    TEST_ASSERT_FALSE(os_queue_receive(q, &v, OS_WAIT_FOREVER));
    /* Wraps around the end of the storage. */
    for (int i = 5; i <= 7; i++) {
        TEST_ASSERT_TRUE(os_queue_send(q, &i, 0));
        TEST_ASSERT_TRUE(os_queue_receive(q, &v, 0));
        TEST_ASSERT_EQUAL(i, v);
    }
}

static void test_mutex_is_not_taken_twice(void)
{
    os_mutex_t m = os_mutex_create();
    TEST_ASSERT_TRUE(os_mutex_take(m, 0));
    TEST_ASSERT_FALSE(os_mutex_take(m, 100));
    TEST_ASSERT_EQUAL(1, m->refused);
    os_mutex_give(m);
    TEST_ASSERT_TRUE(os_mutex_take(m, 0));
}

static void test_semaphore_is_created_free(void)
{
    os_sem_t s = os_sem_create_binary();
    TEST_ASSERT_TRUE(os_sem_take(s, 0));
    TEST_ASSERT_FALSE(os_sem_take(s, 0));
    os_sem_give(s);
    TEST_ASSERT_TRUE(os_sem_take(s, 0));
}

static void test_heap_runs_out(void)
{
    const size_t before = os_heap_free();
    TEST_ASSERT_NOT_NULL(os_alloc(100));
    TEST_ASSERT_EQUAL_size_t(before - 104, os_heap_free()); /* 8-byte aligned */
    TEST_ASSERT_NULL(os_alloc(before));
}

static void test_period_does_not_drift(void)
{
    os_period_t p;
    fake_board_clock.now_ms = 1000;
    os_period_start(&p);
    fake_board_clock.now_ms += 3; /* the work of the task */
    os_period_wait(&p, 10);
    TEST_ASSERT_EQUAL_UINT32(1010, os_now_ms());
    fake_board_clock.now_ms += 25; /* overran: no catch-up wait */
    os_period_wait(&p, 10);
    TEST_ASSERT_EQUAL_UINT32(1035, os_now_ms());
    TEST_ASSERT_EQUAL_UINT32(1020, p.last_tick);
}

static void test_delay_and_clock_move_the_board_time(void)
{
    os_delay_ms(7);
    TEST_ASSERT_EQUAL_UINT32(7, fake_board_clock.now_ms);
    os_clock()->delay_ms(os_clock()->ctx, 5);
    TEST_ASSERT_EQUAL_UINT32(12, os_clock()->now_ms(os_clock()->ctx));
}

static void dummy(void *arg)
{
    (void)arg;
}

static void test_notification_reaches_the_waiting_task(void)
{
    os_task_t t = os_task_create(dummy, "worker", 256, 3, NULL);
    TEST_ASSERT_EQUAL_PTR(t, fake_os_task("worker"));
    TEST_ASSERT_EQUAL(3, t->priority);
    fake_os_current = t;
    TEST_ASSERT_FALSE(os_notify_wait(OS_WAIT_FOREVER));
    os_notify(t);
    os_notify_from_isr(t); /* two before the wait count as one */
    TEST_ASSERT_TRUE(os_notify_wait(0));
    TEST_ASSERT_FALSE(os_notify_wait(0));
}

static void test_critical_sections_nest(void)
{
    os_critical_enter();
    os_critical_enter();
    os_critical_exit();
    TEST_ASSERT_EQUAL(1, fake_os_critical_depth);
    os_critical_exit();
    TEST_ASSERT_EQUAL(0, fake_os_critical_depth);
    TEST_ASSERT_EQUAL(2, fake_os_criticals);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_queue_is_fifo_and_refuses_when_full);
    RUN_TEST(test_mutex_is_not_taken_twice);
    RUN_TEST(test_semaphore_is_created_free);
    RUN_TEST(test_heap_runs_out);
    RUN_TEST(test_period_does_not_drift);
    RUN_TEST(test_delay_and_clock_move_the_board_time);
    RUN_TEST(test_notification_reaches_the_waiting_task);
    RUN_TEST(test_critical_sections_nest);
    return UNITY_END();
}
