/*
 * Journal AO (LR5) on the fake flash: records written step by step, the frame
 * buffer of the camera, a full queue and a flash that fails for a while.
 */
#include <string.h>

#include "fake_board.h"
#include "fake_flash.h"
#include "journal_ao.h"
#include "qp_harness.h"
#include "unity.h"

static fake_flash_t chip;
static journal_t j;
static uint8_t frame[19200];
static struct {
    unsigned steps, locked, unlocked;
} seen;

static void ran(void *ctx, uint64_t start_us, uint32_t spent_us)
{
    (void)ctx;
    (void)start_us;
    (void)spent_us;
    seen.steps++;
}

static void lock(void *ctx)
{
    (void)ctx;
    seen.locked++;
}

static void unlock(void *ctx)
{
    (void)ctx;
    seen.unlocked++;
}

static const journal_meter_t meter = { ran, lock, unlock, NULL };

void setUp(void)
{
    fake_board_reset();
    qp_harness_reset();
    memset(&seen, 0, sizeof seen);
    fake_flash_init(&chip);
    TEST_ASSERT_EQUAL(BUS_OK, journal_init(&j, &chip.dev, board_clock()));
    chip.busy_polls = 3; /* every erase and program takes a few polls */
    Journal_ctor(&j, &meter);
    qp_harness_start(AO_Journal, 7U, 16U);
    for (size_t i = 0; i < sizeof frame; i++) {
        frame[i] = (uint8_t)i;
    }
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, chip.violations);
    TEST_ASSERT_EQUAL_UINT(seen.locked, seen.unlocked);
}

static event_t event(event_type_t type, int32_t value)
{
    return (event_t){ .type = type, .boot = j.boot, .t_us = 1000U, .value = value };
}

/* Runs the AO until the journal has nothing left to do (or the limit). */
static void settle(unsigned limit_ms)
{
    for (unsigned i = 0; i < limit_ms && !journal_idle(&j); i++) {
        qp_harness_tick(1);
    }
    qp_harness_tick(5);
}

static void test_a_record_is_written_and_the_journal_rests(void)
{
    const event_t e = event(EVENT_SENSOR_LOST, 0x1D);
    TEST_ASSERT_TRUE(journal_log(&e));
    (void)qp_harness_run();
    TEST_ASSERT_TRUE(seen.steps > 0U); /* the first step at once, no wait for a tick */
    settle(500);
    TEST_ASSERT_EQUAL_UINT32(1, journal_count(&j));
    TEST_ASSERT_EQUAL_UINT32(1, j.written);
    /* Idle: no poll is armed, nothing more happens. */
    const unsigned steps = seen.steps;
    qp_harness_tick(100);
    TEST_ASSERT_EQUAL_UINT(steps, seen.steps);
}

/* The camera may not take a new frame while a record still reads the old one. */
static void test_the_frame_is_busy_until_its_record_is_written(void)
{
    TEST_ASSERT_FALSE(journal_frame_busy());
    const event_t e = event(EVENT_SHOCK, 3500);
    TEST_ASSERT_TRUE(journal_store(&e, frame, sizeof frame));
    TEST_ASSERT_TRUE(journal_frame_busy());
    qp_harness_tick(10);
    TEST_ASSERT_TRUE(journal_frame_busy());
    settle(5000);
    TEST_ASSERT_FALSE(journal_frame_busy());
    journal_record_t r;
    TEST_ASSERT_EQUAL(BUS_OK, journal_get(&j, 0, &r));
    TEST_ASSERT_EQUAL_UINT32(sizeof frame, r.image_len);
    uint8_t px = 0;
    TEST_ASSERT_EQUAL(BUS_OK, journal_read_image(&j, &r, 300, &px, 1));
    TEST_ASSERT_EQUAL_HEX8((uint8_t)300, px);
}

/* No picture: the frame is not touched. */
static void test_a_record_without_a_picture_leaves_the_frame_free(void)
{
    const event_t e = event(EVENT_SHOCK, 3500);
    TEST_ASSERT_TRUE(journal_store(&e, NULL, 0U));
    TEST_ASSERT_FALSE(journal_frame_busy());
    settle(500);
    TEST_ASSERT_EQUAL_UINT32(1, journal_count(&j));
}

/* More records than journal.c queues: the rest are dropped and counted, as in
 * LR4; a dropped picture frees the frame at once. */
static void test_a_full_queue_drops_and_frees_the_frame(void)
{
    for (int i = 0; i < (int)JOURNAL_PENDING; i++) {
        const event_t e = event(EVENT_TILT, i);
        TEST_ASSERT_TRUE(journal_log(&e));
    }
    (void)qp_harness_run();
    const event_t e = event(EVENT_SHOCK, 3500);
    TEST_ASSERT_TRUE(journal_store(&e, frame, sizeof frame));
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT32(1, j.dropped);
    TEST_ASSERT_FALSE(journal_frame_busy());
    settle(5000);
    TEST_ASSERT_EQUAL_UINT32(JOURNAL_PENDING, j.written);
}

/* The flash fails: the Journal waits JOURNAL_RETRY_MS and goes on; the record
 * is not lost. */
static void test_a_flash_error_is_retried_later(void)
{
    chip.ops_until_failure = 0; /* every transaction fails from now on */
    const event_t e = event(EVENT_DOOR, 200);
    TEST_ASSERT_TRUE(journal_log(&e));
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT32(1, j.errors);
    qp_harness_tick(JOURNAL_RETRY_MS - 10U);
    TEST_ASSERT_EQUAL_UINT32(1, j.errors); /* nothing tried meanwhile */
    chip.ops_until_failure = -1;
    settle(JOURNAL_RETRY_MS + 1000U);
    TEST_ASSERT_EQUAL_UINT32(1, j.written);
    TEST_ASSERT_EQUAL_UINT32(1, journal_count(&j));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_record_is_written_and_the_journal_rests);
    RUN_TEST(test_the_frame_is_busy_until_its_record_is_written);
    RUN_TEST(test_a_record_without_a_picture_leaves_the_frame_free);
    RUN_TEST(test_a_full_queue_drops_and_frees_the_frame);
    RUN_TEST(test_a_flash_error_is_retried_later);
    return UNITY_END();
}
