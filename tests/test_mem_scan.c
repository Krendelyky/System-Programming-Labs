#include "mem_scan.h"
#include "unity.h"

#define PATTERN 0xC5C5C5C5u

static uint32_t ram[64];

void setUp(void)
{
    for (size_t i = 0; i < 64; i++) {
        ram[i] = 0x12345678u;
    }
}

void tearDown(void) {}

static void test_paint_fills_only_the_given_words(void)
{
    mem_paint(&ram[8], 16, PATTERN);
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, ram[7]);
    TEST_ASSERT_EQUAL_HEX32(PATTERN, ram[8]);
    TEST_ASSERT_EQUAL_HEX32(PATTERN, ram[23]);
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, ram[24]);
}

/* The stack grows down from the top: the scan stops at the deepest used word. */
static void test_scan_stops_at_the_deepest_used_word(void)
{
    mem_paint(ram, 64, PATTERN);
    ram[40] = 0; /* deepest stack word */
    ram[50] = PATTERN; /* a used word that happens to hold the pattern */
    TEST_ASSERT_EQUAL(40, mem_untouched_words(ram, 64, PATTERN));
}

static void test_scan_of_untouched_and_empty_ranges(void)
{
    mem_paint(ram, 64, PATTERN);
    TEST_ASSERT_EQUAL(64, mem_untouched_words(ram, 64, PATTERN));
    TEST_ASSERT_EQUAL(0, mem_untouched_words(ram, 0, PATTERN));
    ram[0] = 1;
    TEST_ASSERT_EQUAL(0, mem_untouched_words(ram, 64, PATTERN));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_paint_fills_only_the_given_words);
    RUN_TEST(test_scan_stops_at_the_deepest_used_word);
    RUN_TEST(test_scan_of_untouched_and_empty_ranges);
    return UNITY_END();
}
