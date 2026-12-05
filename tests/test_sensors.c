#include "board.h"
#include "fake_clock.h"
#include "fake_i2c.h"
#include "sensor_fixtures.h"
#include "sensors.h"
#include "unity.h"

static fake_i2c_t i2c;
static fake_clock_t clk;
static sensors_t s;

void setUp(void)
{
    fake_i2c_init(&i2c);
    fake_clock_init(&clk);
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
    fake_i2c_device_t *gyro = fake_i2c_add(&i2c, BOARD_ADDR_L3GD20);
    gyro->st_auto_increment = true;
    gyro->regs[0x0F] = L3GD20_WHO_AM_I;
}

static void test_every_task_stores_a_sample(void)
{
    add_all();
    sensors_init(&s, &i2c.bus, &clk.clock);
    TEST_ASSERT_EQUAL_UINT32(0, s.errors);
    TEST_ASSERT_TRUE(sensors_read_accel(&s));
    TEST_ASSERT_TRUE(sensors_read_gyro(&s));
    TEST_ASSERT_TRUE(sensors_read_mag(&s));
    TEST_ASSERT_TRUE(sensors_start_baro(&s));
    for (int ms = 0; ms < 40; ms++) {
        clk.now_ms++;
        (void)sensors_poll_baro(&s);
    }
    TEST_ASSERT_EQUAL_INT32(1000, s.accel_mg.z);
    TEST_ASSERT_EQUAL_INT32(150, s.air.temperature_dc);
    TEST_ASSERT_EQUAL_UINT32(1, s.accel_count);
    TEST_ASSERT_EQUAL_UINT32(1, s.rate_count);
    TEST_ASSERT_EQUAL_UINT32(1, s.mag_count);
    TEST_ASSERT_EQUAL_UINT32(1, s.air_count);
}

static void test_missing_devices_only_disable_their_tasks(void)
{
    sensors_init(&s, &i2c.bus, &clk.clock);
    TEST_ASSERT_EQUAL_UINT32(3, s.errors);
    const size_t after_init = i2c.count;
    TEST_ASSERT_FALSE(sensors_read_accel(&s));
    TEST_ASSERT_FALSE(sensors_read_gyro(&s));
    TEST_ASSERT_FALSE(sensors_read_mag(&s));
    TEST_ASSERT_FALSE(sensors_start_baro(&s));
    TEST_ASSERT_FALSE(sensors_poll_baro(&s));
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
    fake_i2c_fail_at(&i2c, i2c.count, BUS_ERR_NACK);
    TEST_ASSERT_FALSE(sensors_start_baro(&s));
    TEST_ASSERT_FALSE(sensors_poll_baro(&s));
    TEST_ASSERT_EQUAL_UINT32(0, s.air_count);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_every_task_stores_a_sample);
    RUN_TEST(test_missing_devices_only_disable_their_tasks);
    RUN_TEST(test_failed_read_keeps_the_previous_sample);
    return UNITY_END();
}
