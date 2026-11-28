#include <string.h>

#include "fake_delay.h"
#include "fake_i2c.h"
#include "fake_spi.h"
#include "selftest.h"
#include "sensor_fixtures.h"
#include "unity.h"

#define MAX_LINES 8
#define LINE_SIZE 128

static fake_i2c_t i2c;
static fake_spi_t spi;
static fake_delay_t delay;
static fake_i2c_device_t *lsm, *camera;
static char lines[MAX_LINES][LINE_SIZE];
static size_t line_count;

static void capture(void *ctx, const char *line)
{
    (void)ctx;
    TEST_ASSERT_TRUE(line_count < MAX_LINES);
    TEST_ASSERT_TRUE(strlen(line) < LINE_SIZE);
    strcpy(lines[line_count++], line);
}

/* A healthy board: every device present and plausible. */
void setUp(void)
{
    static const uint8_t jedec[] = { 0xEF, 0x40, 0x16 };
    static const uint8_t one_g_on_z[] = { 0x00, 0x00, 0x00, 0x00, 0x09, 0x40 };

    line_count = 0;
    fake_delay_init(&delay);
    fake_spi_init(&spi);
    fake_spi_reply(&spi, jedec, sizeof jedec);

    fake_i2c_init(&i2c);
    (void)fixture_bmp180(&i2c);
    lsm = fake_i2c_add(&i2c, 0x1D);
    lsm->st_auto_increment = true;
    lsm->regs[0x0F] = 0x49;
    fake_i2c_set(lsm, 0x28, one_g_on_z, sizeof one_g_on_z);
    fake_i2c_device_t *gyro = fake_i2c_add(&i2c, 0x6B);
    gyro->st_auto_increment = true;
    gyro->regs[0x0F] = 0xD7;
    camera = fake_i2c_add(&i2c, 0x21);
    camera->regs[0x0A] = 0x76;
    camera->regs[0x0B] = 0x73;
}

void tearDown(void) {}

static unsigned run(void)
{
    const selftest_env_t env = {
        .i2c = &i2c.bus,
        .flash_spi = &spi.bus,
        .delay = &delay.delay,
        .print = capture,
    };
    return selftest_run(&env);
}

static void test_healthy_board(void)
{
    TEST_ASSERT_EQUAL_UINT(0, run());
    TEST_ASSERT_EQUAL(6, line_count);
    TEST_ASSERT_EQUAL_STRING(
        "SELFTEST;dev=bmp180;status=OK;id=0x55;temp_dC=150;press_Pa=69964", lines[0]);
    TEST_ASSERT_EQUAL_STRING(
        "SELFTEST;dev=lsm303d;status=OK;id=0x49;acc_mg=0,0,1000;mag_mG=0,0,0", lines[1]);
    TEST_ASSERT_EQUAL_STRING(
        "SELFTEST;dev=l3gd20h;status=OK;id=0xD7;rate_mdps=0,0,0", lines[2]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST;dev=w25q32;status=OK;jedec=EF4016", lines[3]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST;dev=ov7670;status=OK;pid=0x76;ver=0x73", lines[4]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST;summary;passed=5;failed=0", lines[5]);
}

static void test_one_failure_does_not_stop_the_others(void)
{
    camera->addr = 0x30;
    TEST_ASSERT_EQUAL_UINT(1, run());
    TEST_ASSERT_EQUAL_STRING("SELFTEST;dev=ov7670;status=NACK;pid=0x00;ver=0x00", lines[4]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST;summary;passed=4;failed=1", lines[5]);
}

static void test_implausible_acceleration_is_reported(void)
{
    static const uint8_t zero[6] = { 0 };
    fake_i2c_set(lsm, 0x28, zero, sizeof zero);
    TEST_ASSERT_EQUAL_UINT(1, run());
    TEST_ASSERT_NOT_NULL(strstr(lines[1], "status=BAD_DATA"));
}

static void test_timeout_and_unexpected_id_are_reported(void)
{
    fake_i2c_fail_at(&i2c, 0, DEV_ERR_TIMEOUT); /* first access: BMP180 ID */
    lsm->regs[0x0F] = 0x00;
    TEST_ASSERT_EQUAL_UINT(2, run());
    TEST_ASSERT_NOT_NULL(strstr(lines[0], "status=TIMEOUT"));
    TEST_ASSERT_NOT_NULL(strstr(lines[1], "status=BAD_ID;id=0x00"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_healthy_board);
    RUN_TEST(test_one_failure_does_not_stop_the_others);
    RUN_TEST(test_implausible_acceleration_is_reported);
    RUN_TEST(test_timeout_and_unexpected_id_are_reported);
    return UNITY_END();
}
