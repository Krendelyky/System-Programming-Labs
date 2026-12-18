#include "board.h"
#include "fake_board.h"
#include "sensor_fixtures.h"
#include "sensors.h"
#include "unity.h"

#define i2c fake_board_i2c
#define clk fake_board_clock

static sensors_t s;

void setUp(void)
{
    fake_board_reset();
}

void tearDown(void) {}

static void add_all(void)
{
    (void)fixture_bmp180(&i2c);
    fake_i2c_device_t *acc = fake_i2c_add(&i2c, BOARD_ADDR_LSM303D);
    acc->st_auto_increment = true;
    acc->regs[0x0F] = LSM303D_WHO_AM_I;
    static const uint8_t one_g_on_z[] = { 0x00, 0x00, 0x00, 0x00, 0x02, 0x10 };
    fake_i2c_set(acc, 0x28, one_g_on_z, sizeof one_g_on_z);
    acc->regs[0x27] = 0x08; /* STATUS_A: a new sample is ready */
    fake_i2c_device_t *gyro = fake_i2c_add(&i2c, BOARD_ADDR_L3GD20);
    gyro->st_auto_increment = true;
    gyro->regs[0x0F] = L3GD20_WHO_AM_I;
}

static void test_every_read_stores_a_sample(void)
{
    add_all();
    sensors_init(&s, &i2c.bus, &clk.clock);
    TEST_ASSERT_EQUAL_UINT32(0, s.errors);
    TEST_ASSERT_TRUE(sensors_read_accel(&s));
    TEST_ASSERT_TRUE(sensors_read_gyro(&s));
    TEST_ASSERT_TRUE(sensors_read_mag(&s));
    TEST_ASSERT_EQUAL_INT32(1000, s.accel_mg.z);
    TEST_ASSERT_EQUAL_UINT32(1, s.accel_count);
    TEST_ASSERT_EQUAL_UINT32(1, s.rate_count);
    TEST_ASSERT_EQUAL_UINT32(1, s.mag_count);
}

/* No new sample since the last read: nothing stored, and it is no error. */
static void test_accel_waits_for_a_new_sample(void)
{
    add_all();
    sensors_init(&s, &i2c.bus, &clk.clock);
    fake_i2c_device_t *acc = &i2c.devices[1];
    TEST_ASSERT_EQUAL_HEX8(BOARD_ADDR_LSM303D, acc->addr);
    acc->regs[0x27] = 0x00;
    TEST_ASSERT_FALSE(sensors_read_accel(&s));
    TEST_ASSERT_EQUAL_UINT32(0, s.accel_count);
    TEST_ASSERT_EQUAL_UINT32(0, s.errors);
    TEST_ASSERT_TRUE(s.acc_ok);
    acc->regs[0x27] = 0x08;
    TEST_ASSERT_TRUE(sensors_read_accel(&s));
    TEST_ASSERT_EQUAL_UINT32(1, s.accel_count);
    TEST_ASSERT_EQUAL_INT32(1000, s.accel_mg.z);
}

static void test_missing_devices_only_disable_their_tasks(void)
{
    sensors_init(&s, &i2c.bus, &clk.clock);
    TEST_ASSERT_EQUAL_UINT32(2, s.errors);
    const size_t after_init = i2c.count;
    TEST_ASSERT_FALSE(sensors_read_accel(&s));
    TEST_ASSERT_FALSE(sensors_read_gyro(&s));
    TEST_ASSERT_FALSE(sensors_read_mag(&s));
    TEST_ASSERT_EQUAL(after_init, i2c.count);
}

static void test_failed_read_keeps_the_previous_sample(void)
{
    add_all();
    sensors_init(&s, &i2c.bus, &clk.clock);
    TEST_ASSERT_TRUE(sensors_read_accel(&s));
    fake_i2c_fail_at(&i2c, i2c.count, BUS_ERR_TIMEOUT);
    TEST_ASSERT_FALSE(sensors_read_accel(&s));
    TEST_ASSERT_EQUAL_INT32(1000, s.accel_mg.z);
    TEST_ASSERT_EQUAL_UINT32(1, s.accel_count);
    TEST_ASSERT_EQUAL_UINT32(1, s.errors);
}

static void test_occasional_errors_do_not_lose_a_device(void)
{
    add_all();
    sensors_init(&s, &i2c.bus, &clk.clock);
    for (int i = 0; i < 10; i++) {
        fake_i2c_fail_at(&i2c, i2c.count, BUS_ERR_TIMEOUT);
        TEST_ASSERT_FALSE(sensors_read_accel(&s));
        TEST_ASSERT_TRUE(sensors_read_mag(&s));
    }
    TEST_ASSERT_TRUE(s.acc_ok);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_every_read_stores_a_sample);
    RUN_TEST(test_accel_waits_for_a_new_sample);
    RUN_TEST(test_missing_devices_only_disable_their_tasks);
    RUN_TEST(test_failed_read_keeps_the_previous_sample);
    RUN_TEST(test_occasional_errors_do_not_lose_a_device);
    return UNITY_END();
}
