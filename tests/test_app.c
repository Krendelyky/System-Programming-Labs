#include <string.h>

#include "app.h"
#include "fake_board.h"
#include "sensor_fixtures.h"
#include "unity.h"

void setUp(void)
{
    fake_board_reset();
}

void tearDown(void) {}

/* Everything App/ needs comes through board.h; no device answers here. */
static void test_start_prints_banner_selftest_and_summary(void)
{
    app_start();
    const char *out = fake_board_console;
    TEST_ASSERT_EQUAL_STRING_LEN("\r\n========================================\r\n"
                                 "hello from STM32 Nucleo-F411RE!\r\n",
                                 out, 77);
    TEST_ASSERT_NOT_NULL(strstr(out, "[INIT] Scanning I2C sensor bus...\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "SELFTEST,lsm303d,FAIL,id=0x00,exp=0x49,err=NACK\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "SELFTEST,summary,FAIL,pass=0,fail=6\r\n"));
    const char *tail = "========================================\r\n";
    TEST_ASSERT_EQUAL_STRING(tail, out + fake_board_console_len - strlen(tail));
}

/* The camera is reset before the first SCCB access. */
static void test_start_resets_camera_first(void)
{
    (void)fixture_bmp180(&fake_board_i2c);
    app_start();
    TEST_ASSERT_EQUAL(2, fake_board_cam_reset.writes);
    TEST_ASSERT_EQUAL(0, fake_board_cam_reset.log[0]);
    TEST_ASSERT_EQUAL(1, fake_board_cam_reset.log[1]);
    TEST_ASSERT_EQUAL(0, fake_board_cam_pwdn.level);
    /* The reset happened at t = 0, before any delay of the self-test. */
    TEST_ASSERT_EQUAL_UINT32(0, fake_board_cam_reset.log_ms[0]);
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "SELFTEST,bmp180,OK"));
}

static void test_tick_waits_one_second_and_prints_uptime(void)
{
    app_tick();
    app_tick();
    TEST_ASSERT_EQUAL_UINT32(2000, fake_board_clock.now_ms);
    TEST_ASSERT_EQUAL_STRING("tick 1\r\ntick 2\r\n", fake_board_console);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_start_prints_banner_selftest_and_summary);
    RUN_TEST(test_start_resets_camera_first);
    RUN_TEST(test_tick_waits_one_second_and_prints_uptime);
    return UNITY_END();
}
