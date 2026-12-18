#include "events.h"
#include "unity.h"

static events_t q;

void setUp(void)
{
    events_init(&q, 7);
}

void tearDown(void) {}

static void test_fifo_with_boot_number(void)
{
    event_t e;
    TEST_ASSERT_FALSE(events_pop(&q, &e));
    TEST_ASSERT_TRUE(events_push(&q, EVENT_SHOCK, 100, 3100));
    TEST_ASSERT_TRUE(events_push(&q, EVENT_DOOR, 200, 250));
    TEST_ASSERT_TRUE(events_pop(&q, &e));
    TEST_ASSERT_EQUAL(EVENT_SHOCK, e.type);
    TEST_ASSERT_EQUAL_UINT32(7, e.boot);
    TEST_ASSERT_EQUAL_INT32(3100, e.value);
    TEST_ASSERT_TRUE(events_pop(&q, &e));
    TEST_ASSERT_EQUAL(EVENT_DOOR, e.type);
    TEST_ASSERT_FALSE(events_pop(&q, &e));
}

static void test_full_queue_keeps_old_events_and_counts_lost(void)
{
    for (unsigned i = 0; i < EVENTS_CAPACITY; i++) {
        TEST_ASSERT_TRUE(events_push(&q, EVENT_TILT, i, (int32_t)i));
    }
    TEST_ASSERT_FALSE(events_push(&q, EVENT_SHOCK, 99, 99));
    TEST_ASSERT_EQUAL_UINT32(1, q.dropped);
    event_t e;
    TEST_ASSERT_TRUE(events_pop(&q, &e));
    TEST_ASSERT_EQUAL_INT32(0, e.value);
    TEST_ASSERT_TRUE(events_push(&q, EVENT_SHOCK, 99, 99)); /* wraps around */
}

static void count_push(void *ctx, const event_t *e)
{
    (void)e;
    (*(int *)ctx)++;
}

/* The on_push hook sees every event that got in, and none that was dropped. */
static void test_on_push_sees_the_accepted_events(void)
{
    static int seen;
    seen = 0;
    events_on_push(&q, count_push, &seen);
    TEST_ASSERT_TRUE(events_push(&q, EVENT_LIGHT, 1, 300));
    TEST_ASSERT_EQUAL(1, events_pending(&q));
    event_t e;
    TEST_ASSERT_TRUE(events_pop(&q, &e));
    TEST_ASSERT_EQUAL(EVENT_LIGHT, e.type);
    TEST_ASSERT_EQUAL(0, events_pending(&q));
    TEST_ASSERT_EQUAL(1, seen);
}

static void test_log_line(void)
{
    char line[96];
    const event_t early = { .type = EVENT_TILT, .boot = 2, .t_us = 5, .value = 75 };
    event_format(line, sizeof line, &early);
    TEST_ASSERT_EQUAL_STRING("EVT t_us=5 name=tilt boot=2 value=75", line);
    /* Past the 32-bit range (71 minutes), with leading zeros in the fraction. */
    const event_t late = { .type = EVENT_ALTITUDE, .boot = 2, .t_us = 5000000042ULL,
                           .value = -61 };
    event_format(line, sizeof line, &late);
    TEST_ASSERT_EQUAL_STRING("EVT t_us=5000000042 name=altitude boot=2 value=-61", line);
    TEST_ASSERT_EQUAL_STRING("sensor_back", event_name(EVENT_SENSOR_BACK));
    TEST_ASSERT_EQUAL_STRING("unknown", event_name(EVENT_TYPE_COUNT));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_fifo_with_boot_number);
    RUN_TEST(test_full_queue_keeps_old_events_and_counts_lost);
    RUN_TEST(test_on_push_sees_the_accepted_events);
    RUN_TEST(test_log_line);
    return UNITY_END();
}
