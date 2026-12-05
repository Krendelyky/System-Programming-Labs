#include <string.h>

#include "fake_clock.h"
#include "fake_flash.h"
#include "journal.h"
#include "unity.h"

static fake_flash_t chip;
static fake_clock_t clk;
static journal_t j;
static uint8_t image[19200];

void setUp(void)
{
    fake_flash_init(&chip);
    fake_clock_init(&clk);
    for (size_t i = 0; i < sizeof image; i++) {
        image[i] = (uint8_t)(i * 7U);
    }
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, chip.violations);
}

static void boot(void)
{
    fake_flash_power_cycle(&chip);
    TEST_ASSERT_EQUAL(BUS_OK, journal_init(&j, &chip.dev, &clk.clock));
}

/* Runs the writer until it has nothing left to do. */
static void drain(void)
{
    for (int i = 0; i < 2000 && !journal_idle(&j); i++) {
        (void)journal_task(&j);
        clk.now_ms++;
    }
    TEST_ASSERT_TRUE(journal_idle(&j));
}

static bool add(int32_t value, const uint8_t *img, size_t len)
{
    const event_t e = { .type = EVENT_SHOCK, .boot = j.boot, .t_us = 5000000000ULL + (uint32_t)value,
                        .value = value };
    return journal_add(&j, &e, img, len);
}

static void test_boot_counter_survives_power_cycles(void)
{
    for (uint32_t n = 1; n <= 5; n++) {
        boot();
        TEST_ASSERT_EQUAL_UINT32(n, j.boot);
    }
}

/* 512 entries fill a sector; the counter moves to the other one and back. */
static void test_boot_counter_rotates_its_two_sectors(void)
{
    for (uint32_t n = 1; n <= 1100; n++) {
        boot();
        TEST_ASSERT_EQUAL_UINT32(n, j.boot);
    }
    TEST_ASSERT_EQUAL_UINT32(2, chip.erases);
}

static void test_record_with_image_is_read_back_after_power_loss(void)
{
    boot();
    TEST_ASSERT_TRUE(add(3100, image, sizeof image));
    TEST_ASSERT_TRUE(journal_uses(&j, image));
    drain();
    TEST_ASSERT_FALSE(journal_uses(&j, image));
    boot();
    TEST_ASSERT_EQUAL_UINT32(1, journal_count(&j));
    journal_record_t r;
    TEST_ASSERT_EQUAL(BUS_OK, journal_get(&j, 0, &r));
    TEST_ASSERT_EQUAL(EVENT_SHOCK, r.event.type);
    TEST_ASSERT_EQUAL_UINT32(1, r.event.boot);
    TEST_ASSERT_TRUE(r.event.t_us == 5000003100ULL);
    TEST_ASSERT_EQUAL_INT32(3100, r.event.value);
    TEST_ASSERT_EQUAL_UINT32(sizeof image, r.image_len);
    static uint8_t back[256];
    TEST_ASSERT_EQUAL(BUS_OK, journal_read_image(&j, &r, 19000, back, 200));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&image[19000], back, 200);
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, journal_read_image(&j, &r, 19000, back, 201));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, journal_get(&j, 1, &r));
}

/* PRD test of FR-10: 25 events, power cycle, the 20 newest are all there. */
static void test_keeps_the_newest_records_when_the_ring_wraps(void)
{
    boot();
    for (int32_t v = 1; v <= 30; v++) {
        TEST_ASSERT_TRUE(add(v, image, 300));
        drain();
    }
    boot();
    TEST_ASSERT_EQUAL_UINT32(JOURNAL_SLOTS - 1U, journal_count(&j));
    for (uint32_t n = 0; n < 20; n++) {
        journal_record_t r;
        TEST_ASSERT_EQUAL(BUS_OK, journal_get(&j, n, &r));
        TEST_ASSERT_EQUAL_INT32(30 - (int32_t)n, r.event.value);
    }
    drain();
    TEST_ASSERT_TRUE(add(31, NULL, 0));
    drain();
    journal_record_t r;
    TEST_ASSERT_EQUAL(BUS_OK, journal_get(&j, 0, &r));
    TEST_ASSERT_EQUAL_INT32(31, r.event.value);
    TEST_ASSERT_EQUAL_UINT32(31, r.seq);
}

/* Power fails at every point of a write: the record is either whole or absent,
 * and the older one is untouched. */
static void test_power_loss_never_leaves_a_broken_record(void)
{
    for (long cut = 0; cut < 400; cut += 7) {
        setUp();
        boot();
        TEST_ASSERT_TRUE(add(1, image, 600));
        drain();
        TEST_ASSERT_TRUE(add(2, image, 600));
        chip.ops_until_failure = cut;
        for (int i = 0; i < 200; i++) {
            (void)journal_task(&j);
        }
        boot();
        const uint32_t n = journal_count(&j);
        TEST_ASSERT_TRUE(n == 1 || n == 2);
        journal_record_t r;
        TEST_ASSERT_EQUAL(BUS_OK, journal_get(&j, n - 1U, &r));
        TEST_ASSERT_EQUAL_INT32(1, r.event.value);
        drain(); /* the half written slot is erased again before reuse */
        TEST_ASSERT_TRUE(add(3, image, 600));
        drain();
        TEST_ASSERT_EQUAL(BUS_OK, journal_get(&j, 0, &r));
        TEST_ASSERT_EQUAL_INT32(3, r.event.value);
    }
}

static void test_writer_never_waits_and_retries_after_an_error(void)
{
    boot();
    drain();
    const uint32_t waited = clk.total_ms;
    TEST_ASSERT_TRUE(add(9, image, 512));
    chip.ops_until_failure = 0;
    TEST_ASSERT_FALSE(journal_task(&j));
    TEST_ASSERT_EQUAL_UINT32(1, j.errors);
    chip.ops_until_failure = -1;
    TEST_ASSERT_FALSE(journal_task(&j)); /* backing off */
    clk.now_ms += JOURNAL_RETRY_MS;
    drain();
    TEST_ASSERT_EQUAL_UINT32(1, journal_count(&j));
    TEST_ASSERT_EQUAL_UINT32(waited, clk.total_ms);
}

static void test_queue_limits_and_missing_flash(void)
{
    boot();
    for (unsigned i = 0; i < JOURNAL_PENDING; i++) {
        TEST_ASSERT_TRUE(add((int32_t)i, NULL, 0));
    }
    TEST_ASSERT_FALSE(add(99, NULL, 0));
    TEST_ASSERT_FALSE(add(99, image, JOURNAL_IMAGE_MAX + 1U));
    TEST_ASSERT_EQUAL_UINT32(2, j.dropped);

    chip.ops_until_failure = 0;
    TEST_ASSERT_EQUAL(BUS_ERR_IO, journal_init(&j, &chip.dev, &clk.clock));
    TEST_ASSERT_FALSE(add(1, NULL, 0));
    TEST_ASSERT_FALSE(journal_task(&j));
    journal_record_t r;
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, journal_get(&j, 0, &r));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_boot_counter_survives_power_cycles);
    RUN_TEST(test_boot_counter_rotates_its_two_sectors);
    RUN_TEST(test_record_with_image_is_read_back_after_power_loss);
    RUN_TEST(test_keeps_the_newest_records_when_the_ring_wraps);
    RUN_TEST(test_power_loss_never_leaves_a_broken_record);
    RUN_TEST(test_writer_never_waits_and_retries_after_an_error);
    RUN_TEST(test_queue_limits_and_missing_flash);
    return UNITY_END();
}
