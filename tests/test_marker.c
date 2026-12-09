#include "fake_board.h"
#include "marker.h"
#include "unity.h"

void setUp(void)
{
    fake_board_reset();
    marker_init();
    fake_board_marker.writes = 0;
}

void tearDown(void) {}

/* One hold: one pulse. */
static void test_single_hold_is_one_pulse(void)
{
    marker_hold();
    TEST_ASSERT_EQUAL_INT(1, fake_board_marker.level);
    marker_release();
    TEST_ASSERT_EQUAL_INT(0, fake_board_marker.level);
    TEST_ASSERT_EQUAL(2, fake_board_marker.writes);
}

/* LR4: a command that ends inside an incident does not cut its pulse. */
static void test_overlapping_holds_keep_the_pin_high(void)
{
    marker_hold(); /* incident */
    marker_hold(); /* console command */
    marker_release();
    TEST_ASSERT_EQUAL_INT(1, fake_board_marker.level);
    TEST_ASSERT_EQUAL(1U, marker_holds());
    marker_release();
    TEST_ASSERT_EQUAL_INT(0, fake_board_marker.level);
    TEST_ASSERT_EQUAL(2, fake_board_marker.writes); /* no edge in between */
}

static void test_release_without_hold_is_ignored(void)
{
    marker_release();
    TEST_ASSERT_EQUAL(0U, marker_holds());
    TEST_ASSERT_EQUAL(0, fake_board_marker.writes);
    marker_hold();
    TEST_ASSERT_EQUAL_INT(1, fake_board_marker.level);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_single_hold_is_one_pulse);
    RUN_TEST(test_overlapping_holds_keep_the_pin_high);
    RUN_TEST(test_release_without_hold_is_ignored);
    return UNITY_END();
}
