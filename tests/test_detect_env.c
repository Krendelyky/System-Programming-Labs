#include "detect_env.h"
#include "unity.h"

static altitude_t altitude;
static corridor_t corridor;

void setUp(void)
{
    altitude = (altitude_t){ 0 };
    corridor = (corridor_t){ 0 };
}

void tearDown(void) {}

/* BMP180 datasheet, section 3.6: 1013.25 hPa is 0 m; 1 hPa is about 8.43 m there. */
static void test_barometric_formula(void)
{
    TEST_ASSERT_EQUAL_INT32(0, altitude_dm(101325));
    TEST_ASSERT_INT32_WITHIN(2, 83, altitude_dm(101225));
    TEST_ASSERT_INT32_WITHIN(20, 9880, altitude_dm(90000));
}

static bool height(int32_t pa, uint32_t t, int32_t *change)
{
    return altitude_feed(&altitude, pa, 50, t, change);
}

static void test_fast_climb_and_descent(void)
{
    int32_t change = 0;
    TEST_ASSERT_FALSE(height(101325, 0, &change));
    TEST_ASSERT_FALSE(height(101290, 1000, &change)); /* 2.9 m */
    TEST_ASSERT_TRUE(height(101255, 2000, &change));  /* 5.9 m */
    TEST_ASSERT_INT32_WITHIN(2, 59, change);
    TEST_ASSERT_FALSE(height(101255, 3000, &change)); /* the window started anew */
    TEST_ASSERT_TRUE(height(101325, 4000, &change));
    TEST_ASSERT_LESS_THAN_INT32(-50, change);
}

/* The same 6 m spread over more than a minute is weather or a slow lift. */
static void test_slow_change_is_not_an_event(void)
{
    int32_t change = 0;
    for (uint32_t i = 0; i <= 200; i++) {
        TEST_ASSERT_FALSE(height(101325 - (int32_t)(i * 70 / 140), i * 1000, &change));
    }
}

/* Faster than one sample per second: the ring drops the oldest. */
static void test_window_never_overflows(void)
{
    int32_t change = 0;
    for (uint32_t i = 0; i < 3 * ALTITUDE_WINDOW_SAMPLES; i++) {
        TEST_ASSERT_FALSE(height(101325, i * 10, &change));
    }
    TEST_ASSERT_EQUAL(ALTITUDE_WINDOW_SAMPLES, altitude.count);
}

static bool temp(int32_t dc, uint32_t t)
{
    return corridor_feed(&corridor, dc, 20, 80, 60000, t);
}

static void test_corridor_needs_a_minute_outside(void)
{
    TEST_ASSERT_FALSE(temp(50, 0));
    TEST_ASSERT_FALSE(temp(90, 1000));
    TEST_ASSERT_FALSE(temp(90, 61000)); /* exactly a minute: not longer */
    TEST_ASSERT_TRUE(temp(90, 61001));
    TEST_ASSERT_FALSE(temp(95, 200000)); /* once per excursion */
    TEST_ASSERT_FALSE(temp(80, 201000)); /* the limit itself is inside */
    TEST_ASSERT_FALSE(temp(10, 202000));
    TEST_ASSERT_FALSE(temp(30, 230000)); /* back in time */
    TEST_ASSERT_FALSE(temp(10, 240000));
    TEST_ASSERT_TRUE(temp(10, 301000));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_barometric_formula);
    RUN_TEST(test_fast_climb_and_descent);
    RUN_TEST(test_slow_change_is_not_an_event);
    RUN_TEST(test_window_never_overflows);
    RUN_TEST(test_corridor_needs_a_minute_outside);
    return UNITY_END();
}
