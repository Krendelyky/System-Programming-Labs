/*
 * FR-09: at most one picture every 3 s (LR5: the Camera AO takes the frame
 * itself, test_camera.c; snapshot.c keeps the limit and the counters).
 */
#include "snapshot.h"
#include "unity.h"

static snapshot_t s;

void setUp(void)
{
    snapshot_init(&s);
}

void tearDown(void) {}

static void test_the_first_picture_is_allowed(void)
{
    TEST_ASSERT_TRUE(snapshot_allowed(&s, 123456U));
    TEST_ASSERT_EQUAL_UINT32(0, s.limited);
}

static void test_rate_limit(void)
{
    TEST_ASSERT_TRUE(snapshot_allowed(&s, 0));
    TEST_ASSERT_FALSE(snapshot_allowed(&s, 2999));
    TEST_ASSERT_EQUAL_UINT32(1, s.limited);
    TEST_ASSERT_TRUE(snapshot_allowed(&s, 3000));
    TEST_ASSERT_FALSE(snapshot_allowed(&s, 3001));
    TEST_ASSERT_EQUAL_UINT32(2, s.limited);
}

/* The millisecond counter wraps after 49 days; the difference still works. */
static void test_rate_limit_across_the_wrap(void)
{
    TEST_ASSERT_TRUE(snapshot_allowed(&s, 0xFFFFFF00U));
    TEST_ASSERT_FALSE(snapshot_allowed(&s, 0x00000100U));
    TEST_ASSERT_TRUE(snapshot_allowed(&s, 0x00000C00U));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_first_picture_is_allowed);
    RUN_TEST(test_rate_limit);
    RUN_TEST(test_rate_limit_across_the_wrap);
    return UNITY_END();
}
