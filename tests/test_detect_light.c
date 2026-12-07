#include "detect_light.h"
#include "unity.h"

/* Darkness values measured on the stand (exposure x gain x16, CLKRC 3). */
#define DARK      252464U /* exposure 509, gain 0x0FF   */
#define DARK_LOW  171024U /* the gain wandering in the dark: x1.48 */
#define ROOM      89584U  /* room light: exposure 509, gain 0x076: x2.8 */
#define TORCH     1024U   /* torch at the lens: exposure 64, gain 0 */

static light_t l;
static int32_t ratio;

void setUp(void)
{
    l = (light_t){ 0 };
    ratio = -1;
}

void tearDown(void) {}

static unsigned feed(uint32_t darkness, unsigned samples)
{
    unsigned events = 0;
    for (unsigned i = 0; i < samples; i++) {
        events += light_feed(&l, darkness, 200, &ratio) ? 1U : 0U;
    }
    return events;
}

static void test_reference_is_the_average_of_the_first_samples(void)
{
    TEST_ASSERT_FALSE(light_feed(&l, 100, 200, &ratio));
    TEST_ASSERT_FALSE(light_feed(&l, 200, 200, &ratio));
    TEST_ASSERT_FALSE(light_feed(&l, 300, 200, &ratio));
    TEST_ASSERT_EQUAL_UINT32(200, l.reference);
    TEST_ASSERT_EQUAL(-1, ratio);
}

static void test_room_light_switched_on_is_one_event(void)
{
    TEST_ASSERT_EQUAL(0, feed(DARK, LIGHT_REFERENCE_SAMPLES));
    TEST_ASSERT_EQUAL(0, feed(ROOM, LIGHT_CONFIRM_SAMPLES - 1U));
    TEST_ASSERT_EQUAL(1, feed(ROOM, 1));
    TEST_ASSERT_INT32_WITHIN(1, 281, ratio);
    TEST_ASSERT_EQUAL(0, feed(ROOM, 20)); /* the light stays on: no repeats */
    TEST_ASSERT_EQUAL(0, feed(TORCH, 5)); /* brighter still: same episode */
}

static void test_dark_noise_and_a_short_flash_are_ignored(void)
{
    TEST_ASSERT_EQUAL(0, feed(DARK, LIGHT_REFERENCE_SAMPLES));
    TEST_ASSERT_EQUAL(0, feed(DARK_LOW, 30));
    TEST_ASSERT_EQUAL(0, feed(TORCH, LIGHT_CONFIRM_SAMPLES - 1U)); /* a flash */
    TEST_ASSERT_EQUAL(0, feed(DARK, 1));
    TEST_ASSERT_EQUAL(0, feed(TORCH, LIGHT_CONFIRM_SAMPLES - 1U));
}

static void test_next_event_needs_the_light_off_first(void)
{
    TEST_ASSERT_EQUAL(0, feed(DARK, LIGHT_REFERENCE_SAMPLES));
    TEST_ASSERT_EQUAL(1, feed(ROOM, LIGHT_CONFIRM_SAMPLES));
    /* 160 % is above 3/4 of the limit (150 %): still counts as lit. */
    TEST_ASSERT_EQUAL(0, feed(DARK * 100U / 160U, 5));
    TEST_ASSERT_EQUAL(0, feed(ROOM, 5));
    TEST_ASSERT_EQUAL(0, feed(DARK, 1)); /* off */
    TEST_ASSERT_EQUAL(1, feed(ROOM, LIGHT_CONFIRM_SAMPLES));
}

static void test_armed_in_the_light_ignores_darkness(void)
{
    TEST_ASSERT_EQUAL(0, feed(ROOM, LIGHT_REFERENCE_SAMPLES));
    TEST_ASSERT_EQUAL(0, feed(DARK, 10));
    TEST_ASSERT_EQUAL(1, feed(TORCH, LIGHT_CONFIRM_SAMPLES)); /* x87 brighter */
}

static void test_zero_darkness_saturates(void)
{
    TEST_ASSERT_EQUAL(0, feed(0xFFFFFFFFU, LIGHT_REFERENCE_SAMPLES));
    TEST_ASSERT_EQUAL(1, feed(0, LIGHT_CONFIRM_SAMPLES));
    TEST_ASSERT_EQUAL_INT32(INT32_MAX, ratio);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_reference_is_the_average_of_the_first_samples);
    RUN_TEST(test_room_light_switched_on_is_one_event);
    RUN_TEST(test_dark_noise_and_a_short_flash_are_ignored);
    RUN_TEST(test_next_event_needs_the_light_off_first);
    RUN_TEST(test_armed_in_the_light_ignores_darkness);
    RUN_TEST(test_zero_darkness_saturates);
    return UNITY_END();
}
