#include "detect_site.h"
#include "unity.h"

static vibration_t vibration;
static door_t door;
static uint32_t now;

void setUp(void)
{
    vibration = (vibration_t){ 0 };
    door = (door_t){ 0 };
    now = 0;
}

void tearDown(void) {}

/* Samples every 10 ms alternating +-amplitude on x around gravity on z, for one
 * window. Returns the number of events and the last reported RMS. */
static unsigned window(int32_t amplitude, int32_t *rms)
{
    unsigned events = 0;
    do {
        const vec3_t a = { (now / 10) % 2 ? amplitude : -amplitude, 0, 1000 };
        events += vibration_feed(&vibration, &a, 100, now, rms) ? 1U : 0U;
        now += 10;
    } while (vibration.n != 0U);
    return events;
}

static void test_gravity_alone_is_no_vibration(void)
{
    int32_t rms = -1;
    TEST_ASSERT_EQUAL(0, window(0, &rms));
    TEST_ASSERT_EQUAL(0, window(50, &rms));
}

static void test_one_event_per_vibration_episode(void)
{
    int32_t rms = 0;
    TEST_ASSERT_EQUAL(1, window(200, &rms));
    TEST_ASSERT_INT32_WITHIN(2, 200, rms);
    TEST_ASSERT_EQUAL(0, window(200, &rms)); /* still the same episode */
    TEST_ASSERT_EQUAL(0, window(90, &rms));  /* above 80 %: not over yet */
    TEST_ASSERT_EQUAL(0, window(200, &rms));
    TEST_ASSERT_EQUAL(0, window(10, &rms));
    TEST_ASSERT_EQUAL(1, window(200, &rms));
}

static void test_a_starved_window_is_ignored(void)
{
    int32_t rms = 0;
    const vec3_t high = { 900, 0, 1000 }, low = { -900, 0, 1000 };
    TEST_ASSERT_FALSE(vibration_feed(&vibration, &high, 100, 0, &rms));
    TEST_ASSERT_FALSE(vibration_feed(&vibration, &low, 100, 1500, &rms));
}

static bool field(int32_t x, int32_t *change)
{
    const vec3_t m = { x, -200, 400 };
    return door_feed(&door, &m, 150, change);
}

static void test_door_opens_once_and_closes_with_hysteresis(void)
{
    int32_t change = 0;
    TEST_ASSERT_FALSE(field(96, &change));
    TEST_ASSERT_FALSE(field(104, &change));
    TEST_ASSERT_FALSE(field(100, &change));
    TEST_ASSERT_FALSE(field(100, &change));
    TEST_ASSERT_INT32_WITHIN(1, 100, door.reference.x);
    TEST_ASSERT_FALSE(field(400, &change)); /* one sample is a spike */
    TEST_ASSERT_FALSE(field(100, &change));
    TEST_ASSERT_FALSE(field(400, &change));
    TEST_ASSERT_TRUE(field(400, &change));
    TEST_ASSERT_INT32_WITHIN(2, 300, change);
    TEST_ASSERT_FALSE(field(400, &change));
    TEST_ASSERT_FALSE(field(200, &change)); /* between half and full limit */
    TEST_ASSERT_FALSE(field(400, &change));
    TEST_ASSERT_FALSE(field(400, &change));
    TEST_ASSERT_FALSE(field(100, &change)); /* closed */
    TEST_ASSERT_FALSE(field(400, &change));
    TEST_ASSERT_TRUE(field(400, &change));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_gravity_alone_is_no_vibration);
    RUN_TEST(test_one_event_per_vibration_episode);
    RUN_TEST(test_a_starved_window_is_ignored);
    RUN_TEST(test_door_opens_once_and_closes_with_hysteresis);
    return UNITY_END();
}
