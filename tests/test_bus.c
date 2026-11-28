#include "bus.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

/* The names are part of the self-test output format. */
static void test_status_names(void)
{
    TEST_ASSERT_EQUAL_STRING("OK", dev_status_str(DEV_OK));
    TEST_ASSERT_EQUAL_STRING("NACK", dev_status_str(DEV_ERR_NACK));
    TEST_ASSERT_EQUAL_STRING("TIMEOUT", dev_status_str(DEV_ERR_TIMEOUT));
    TEST_ASSERT_EQUAL_STRING("IO", dev_status_str(DEV_ERR_IO));
    TEST_ASSERT_EQUAL_STRING("BAD_ID", dev_status_str(DEV_ERR_ID));
    TEST_ASSERT_EQUAL_STRING("BAD_ARG", dev_status_str(DEV_ERR_ARG));
    TEST_ASSERT_EQUAL_STRING("BAD_DATA", dev_status_str(DEV_ERR_DATA));
    TEST_ASSERT_EQUAL_STRING("UNKNOWN", dev_status_str((dev_status_t)99));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_status_names);
    return UNITY_END();
}
