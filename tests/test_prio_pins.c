/*
 * LR5: the encoding of the task priority on PB1, PB2, PB4 and PB5.
 */
#include "prio_pins.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#define CLEAR_ALL (0x0036u << 16)

static void test_idle_clears_every_pin(void)
{
    TEST_ASSERT_EQUAL_HEX32(CLEAR_ALL, prio_pins_bsrr(0U));
}

static void test_each_bit_goes_to_its_pin(void)
{
    TEST_ASSERT_EQUAL_HEX32(CLEAR_ALL | (1u << 1), prio_pins_bsrr(1U)); /* PB1 */
    TEST_ASSERT_EQUAL_HEX32(CLEAR_ALL | (1u << 2), prio_pins_bsrr(2U)); /* PB2 */
    TEST_ASSERT_EQUAL_HEX32(CLEAR_ALL | (1u << 4), prio_pins_bsrr(4U)); /* PB4 */
    TEST_ASSERT_EQUAL_HEX32(CLEAR_ALL | (1u << 5), prio_pins_bsrr(8U)); /* PB5 */
}

static void test_the_priorities_of_the_aos_are_distinct(void)
{
    for (uint32_t p = 0; p <= 9U; p++) {
        const uint32_t set = prio_pins_bsrr(p) & 0xFFFFu;
        TEST_ASSERT_EQUAL_HEX32(0U, set & ~(uint32_t)PRIO_PINS_MASK); /* only the four pins */
        for (uint32_t q = 0; q < p; q++) {
            TEST_ASSERT_NOT_EQUAL_UINT32(prio_pins_bsrr(q), prio_pins_bsrr(p));
        }
    }
}

static void test_a_larger_number_is_cut_to_four_bits(void)
{
    TEST_ASSERT_EQUAL_HEX32(prio_pins_bsrr(1U), prio_pins_bsrr(17U));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_idle_clears_every_pin);
    RUN_TEST(test_each_bit_goes_to_its_pin);
    RUN_TEST(test_the_priorities_of_the_aos_are_distinct);
    RUN_TEST(test_a_larger_number_is_cut_to_four_bits);
    return UNITY_END();
}
