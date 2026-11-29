#include "bus.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

/* The names are part of the self-test format (err=<name>, docs/contracts.md). */
static void test_status_names(void)
{
    TEST_ASSERT_EQUAL_STRING("OK", bus_status_str(BUS_OK));
    TEST_ASSERT_EQUAL_STRING("NACK", bus_status_str(BUS_ERR_NACK));
    TEST_ASSERT_EQUAL_STRING("TIMEOUT", bus_status_str(BUS_ERR_TIMEOUT));
    TEST_ASSERT_EQUAL_STRING("BUSY", bus_status_str(BUS_ERR_BUSY));
    TEST_ASSERT_EQUAL_STRING("PARAM", bus_status_str(BUS_ERR_PARAM));
    TEST_ASSERT_EQUAL_STRING("IO", bus_status_str(BUS_ERR_IO));
    TEST_ASSERT_EQUAL_STRING("ID", bus_status_str(BUS_ERR_ID));
    TEST_ASSERT_EQUAL_STRING("DATA", bus_status_str(BUS_ERR_DATA));
    TEST_ASSERT_EQUAL_STRING("IO", bus_status_str((bus_status_t)99));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_status_names);
    return UNITY_END();
}
