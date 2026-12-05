#include "fake_board.h"
#include "fake_flash.h"
#include "snapshot.h"
#include "unity.h"

static snapshot_t s;
static journal_t j;
static fake_flash_t chip;

void setUp(void)
{
    fake_board_reset();
    fake_flash_init(&chip);
    TEST_ASSERT_EQUAL(BUS_OK, journal_init(&j, &chip.dev, board_clock()));
    snapshot_init(&s);
}

void tearDown(void) {}

/* The marker frames the capture: high just before, low right after. */
static void test_capture_is_framed_by_the_marker(void)
{
    const uint8_t *frame = snapshot_take(&s, &j, 100);
    TEST_ASSERT_EQUAL_PTR(s.frame, frame);
    TEST_ASSERT_EQUAL_HEX8(0x80, frame[SNAPSHOT_SIZE - 1U]);
    TEST_ASSERT_EQUAL(2, fake_board_marker.writes);
    TEST_ASSERT_EQUAL(1, fake_board_marker.log[0]);
    TEST_ASSERT_EQUAL(0, fake_board_marker.log[1]);
}

/* FR-09: not more often than once in 3 s. */
static void test_rate_limit(void)
{
    TEST_ASSERT_NOT_NULL(snapshot_take(&s, &j, 0));
    TEST_ASSERT_NULL(snapshot_take(&s, &j, 2999));
    TEST_ASSERT_EQUAL_UINT32(1, s.limited);
    TEST_ASSERT_EQUAL(1, fake_board_captures);
    TEST_ASSERT_NOT_NULL(snapshot_take(&s, &j, 3000));
    TEST_ASSERT_EQUAL_UINT32(2, s.taken);
}

static void test_buffer_in_use_by_the_journal_is_not_overwritten(void)
{
    const uint8_t *frame = snapshot_take(&s, &j, 0);
    const event_t e = { .type = EVENT_SHOCK };
    TEST_ASSERT_TRUE(journal_add(&j, &e, frame, SNAPSHOT_SIZE));
    TEST_ASSERT_NULL(snapshot_take(&s, &j, 5000));
    TEST_ASSERT_EQUAL_UINT32(1, s.busy);
    TEST_ASSERT_EQUAL(1, fake_board_captures);
}

static void test_camera_failure_gives_no_frame(void)
{
    fake_board_camera_status = BUS_ERR_TIMEOUT;
    TEST_ASSERT_NULL(snapshot_take(&s, &j, 0));
    TEST_ASSERT_EQUAL_UINT32(1, s.failed);
    TEST_ASSERT_EQUAL(0, fake_board_marker.level);
    /* A failing camera is not retried in a burst either. */
    TEST_ASSERT_NULL(snapshot_take(&s, &j, 100));
    TEST_ASSERT_EQUAL(1, fake_board_captures);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_capture_is_framed_by_the_marker);
    RUN_TEST(test_rate_limit);
    RUN_TEST(test_buffer_in_use_by_the_journal_is_not_overwritten);
    RUN_TEST(test_camera_failure_gives_no_frame);
    return UNITY_END();
}
