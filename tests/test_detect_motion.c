#include "detect_motion.h"
#include "unity.h"

static peak_t peak;
static tilt_t tilt;

void setUp(void)
{
    peak = (peak_t){ 0 };
    tilt = (tilt_t){ 0 };
}

void tearDown(void) {}

static bool feed(int32_t value, uint32_t t, int32_t *out)
{
    return peak_feed(&peak, value, 3000, t, out);
}

static void test_one_event_per_shock_with_its_peak(void)
{
    int32_t v = 0;
    TEST_ASSERT_FALSE(feed(1000, 0, &v));
    TEST_ASSERT_FALSE(feed(3000, 10, &v)); /* the threshold itself is not above it */
    TEST_ASSERT_FALSE(feed(3200, 20, &v));
    TEST_ASSERT_FALSE(feed(4100, 30, &v));
    TEST_ASSERT_TRUE(feed(1100, 40, &v));
    TEST_ASSERT_EQUAL_INT32(4100, v);
    TEST_ASSERT_FALSE(feed(1000, 50, &v));
}

/* A long excursion is reported after PEAK_REPORT_MS, and only once; values
 * around the threshold do not retrigger (hysteresis at 80 %). */
static void test_long_excursion_is_reported_early_and_once(void)
{
    int32_t v = 0;
    TEST_ASSERT_FALSE(feed(3500, 0, &v));
    TEST_ASSERT_FALSE(feed(3600, 40, &v));
    TEST_ASSERT_TRUE(feed(3400, 50, &v));
    TEST_ASSERT_EQUAL_INT32(3600, v);
    TEST_ASSERT_FALSE(feed(2900, 60, &v));
    TEST_ASSERT_FALSE(feed(3500, 500, &v));
    TEST_ASSERT_FALSE(feed(2000, 510, &v)); /* released */
    TEST_ASSERT_FALSE(feed(3100, 1520, &v)); /* a new incident after the quiet time */
    TEST_ASSERT_TRUE(feed(100, 1530, &v));
}

/* Turning the board by hand: the rate crosses the threshold again and again.
 * One event until it has stayed below for PEAK_QUIET_MS. */
static void test_repeated_crossings_are_one_incident(void)
{
    int32_t v = 0;
    TEST_ASSERT_FALSE(feed(3500, 0, &v));
    TEST_ASSERT_TRUE(feed(1000, 10, &v));
    for (uint32_t t = 300; t <= 1500; t += 300) { /* every 300 ms, quiet < 1 s */
        TEST_ASSERT_FALSE(feed(5000, t, &v));
        TEST_ASSERT_FALSE(feed(1000, t + 100, &v));
    }
    TEST_ASSERT_FALSE(feed(3500, 1600 + PEAK_QUIET_MS - 1, &v));
    TEST_ASSERT_FALSE(feed(1000, 1600 + PEAK_QUIET_MS, &v)); /* still the same one */
    TEST_ASSERT_FALSE(feed(3800, 2600 + PEAK_QUIET_MS, &v)); /* quiet for 1 s: new */
    TEST_ASSERT_TRUE(feed(1000, 2610 + PEAK_QUIET_MS, &v));
    TEST_ASSERT_EQUAL_INT32(3800, v);
}

static const vec3_t upright = { 0, 0, 1000 };
static const vec3_t on_side = { 1000, 0, 0 };   /* 90 deg */
static const vec3_t leaning = { 500, 0, 866 };  /* 30 deg */

static bool lean(const vec3_t *a, uint32_t t, int32_t *deg)
{
    return tilt_feed(&tilt, a, 60, 1000, t, deg);
}

/* PRD test of FR-02: 90 deg for 2 s is an event, 30 deg is not. */
static void test_tilt_needs_angle_and_duration(void)
{
    int32_t deg = 0;
    TEST_ASSERT_FALSE(lean(&upright, 0, &deg));
    TEST_ASSERT_FALSE(lean(&leaning, 100, &deg));
    TEST_ASSERT_FALSE(lean(&leaning, 5000, &deg));
    TEST_ASSERT_FALSE(lean(&on_side, 6000, &deg));
    TEST_ASSERT_FALSE(lean(&on_side, 7000, &deg)); /* exactly 1 s: not longer */
    TEST_ASSERT_TRUE(lean(&on_side, 7010, &deg));
    TEST_ASSERT_EQUAL_INT32(90, deg);
    TEST_ASSERT_FALSE(lean(&on_side, 9000, &deg));
    TEST_ASSERT_FALSE(lean(&upright, 9100, &deg));
    TEST_ASSERT_FALSE(lean(&on_side, 9200, &deg));
    TEST_ASSERT_TRUE(lean(&on_side, 10300, &deg)); /* a new excursion */
}

static void test_short_tilt_and_shock_samples_are_ignored(void)
{
    static const vec3_t shock = { 4000, 0, 0 }, free_fall = { 0, 0, 100 };
    int32_t deg = 0;
    TEST_ASSERT_FALSE(lean(&shock, 0, &deg)); /* not a reference */
    TEST_ASSERT_FALSE(lean(&upright, 10, &deg));
    TEST_ASSERT_FALSE(lean(&on_side, 20, &deg));
    TEST_ASSERT_FALSE(lean(&upright, 500, &deg)); /* back before 1 s */
    TEST_ASSERT_FALSE(lean(&on_side, 600, &deg));
    TEST_ASSERT_FALSE(lean(&free_fall, 1700, &deg));
    TEST_ASSERT_TRUE(lean(&on_side, 1710, &deg));
}

static void test_norm(void)
{
    const vec3_t v = { 3000, -4000, 0 };
    TEST_ASSERT_EQUAL_UINT32(5000, vec3_norm(&v));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_one_event_per_shock_with_its_peak);
    RUN_TEST(test_long_excursion_is_reported_early_and_once);
    RUN_TEST(test_repeated_crossings_are_one_incident);
    RUN_TEST(test_tilt_needs_angle_and_duration);
    RUN_TEST(test_short_tilt_and_shock_samples_are_ignored);
    RUN_TEST(test_norm);
    return UNITY_END();
}
