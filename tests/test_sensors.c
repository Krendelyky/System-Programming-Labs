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

static void test_every_task_stores_a_sample(void)
{
    add_all();
    sensors_init(&s, &i2c.bus, &clk.clock);
    TEST_ASSERT_EQUAL_UINT32(0, s.errors);
    TEST_ASSERT_TRUE(sensors_read_accel(&s));
    TEST_ASSERT_TRUE(sensors_read_gyro(&s));
    TEST_ASSERT_TRUE(sensors_read_mag(&s));
    TEST_ASSERT_TRUE(sensors_start_baro(&s));
    TEST_ASSERT_TRUE(sensors_baro_busy(&s));
    /* As the barometer task does it (LR4): sleep until a step is due, collect it. */
    for (int step = 0; step < 4 && sensors_baro_busy(&s); step++) {
        TEST_ASSERT_GREATER_THAN_UINT32(0, sensors_baro_wait_ms(&s));
        clk.now_ms += sensors_baro_wait_ms(&s);
        TEST_ASSERT_TRUE(sensors_poll_baro(&s));
    }
    TEST_ASSERT_FALSE(sensors_baro_busy(&s));
    TEST_ASSERT_EQUAL_UINT32(0, sensors_baro_wait_ms(&s));
    TEST_ASSERT_EQUAL_INT32(1000, s.accel_mg.z);
    TEST_ASSERT_EQUAL_INT32(150, s.air.temperature_dc);
    TEST_ASSERT_EQUAL_UINT32(1, s.accel_count);
    TEST_ASSERT_EQUAL_UINT32(1, s.rate_count);
    TEST_ASSERT_EQUAL_UINT32(1, s.mag_count);
    TEST_ASSERT_EQUAL_UINT32(1, s.air_count);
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
    TEST_ASSERT_EQUAL_UINT32(3, s.errors);
    const size_t after_init = i2c.count;
    TEST_ASSERT_FALSE(sensors_read_accel(&s));
    TEST_ASSERT_FALSE(sensors_read_gyro(&s));
    TEST_ASSERT_FALSE(sensors_read_mag(&s));
    TEST_ASSERT_FALSE(sensors_start_baro(&s));
    TEST_ASSERT_FALSE(sensors_poll_baro(&s));
    TEST_ASSERT_FALSE(sensors_baro_busy(&s));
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

static void expect_event(events_t *q, event_type_t type, int32_t addr)
{
    event_t e;
    TEST_ASSERT_TRUE(events_pop(q, &e));
    TEST_ASSERT_EQUAL(type, e.type);
    TEST_ASSERT_EQUAL_INT32(addr, e.value);
}

/* FR-12 and scenario "device failure": the dead gyroscope is left alone after
 * three failures, probed again, and taken back when it answers. */
static void test_lost_device_is_probed_and_taken_back(void)
{
    add_all();
    events_t q;
    events_init(&q, 1);
    sensors_init(&s, &i2c.bus, &clk.clock);
    s.events = &q;
    TEST_ASSERT_FALSE(sensors_recover(&s)); /* nothing to do */
    TEST_ASSERT_EQUAL(0, fake_board_i2c_resets);

    fake_i2c_device_t *gyro = &i2c.devices[i2c.device_count - 1];
    gyro->addr = 0x30; /* unplugged */
    for (unsigned i = 0; i < SENSORS_FAILURES_TO_LOSE; i++) {
        TEST_ASSERT_TRUE(s.gyro_ok);
        TEST_ASSERT_FALSE(sensors_read_gyro(&s));
    }
    TEST_ASSERT_FALSE(s.gyro_ok);
    expect_event(&q, EVENT_SENSOR_LOST, BOARD_ADDR_L3GD20);
    const size_t quiet = i2c.count;
    TEST_ASSERT_FALSE(sensors_read_gyro(&s));
    TEST_ASSERT_EQUAL(quiet, i2c.count);

    TEST_ASSERT_TRUE(sensors_recover(&s));
    TEST_ASSERT_FALSE(s.gyro_ok);
    TEST_ASSERT_EQUAL(0, events_pending(&q));

    gyro->addr = BOARD_ADDR_L3GD20;
    TEST_ASSERT_TRUE(sensors_recover(&s));
    TEST_ASSERT_TRUE(s.gyro_ok);
    TEST_ASSERT_EQUAL(2, fake_board_i2c_resets);
    expect_event(&q, EVENT_SENSOR_BACK, BOARD_ADDR_L3GD20);
    TEST_ASSERT_TRUE(sensors_read_gyro(&s));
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

static void test_dead_barometer_is_lost_too(void)
{
    add_all();
    sensors_init(&s, &i2c.bus, &clk.clock);
    for (unsigned i = 0; i < SENSORS_FAILURES_TO_LOSE; i++) {
        TEST_ASSERT_TRUE(sensors_start_baro(&s));
        fake_i2c_fail_at(&i2c, i2c.count, BUS_ERR_NACK);
        clk.now_ms += 10;
        TEST_ASSERT_FALSE(sensors_poll_baro(&s));
    }
    TEST_ASSERT_FALSE(s.baro_ok);
}

/* LR5: with the IMU devices owned by the Imu AO, recovery leaves them alone. */
static void test_recovery_skips_the_imu_devices_it_does_not_own(void)
{
    (void)fixture_bmp180(&i2c); /* no LSM303D, no L3GD20 */
    sensors_init(&s, &i2c.bus, &clk.clock);
    TEST_ASSERT_FALSE(s.acc_ok);
    s.imu_owned = true;
    TEST_ASSERT_FALSE(sensors_recover(&s)); /* the barometer works: nothing to do */
    s.baro_ok = false;
    const size_t before = i2c.count;
    TEST_ASSERT_TRUE(sensors_recover(&s));
    for (size_t i = before; i < i2c.count; i++) {
        TEST_ASSERT_NOT_EQUAL(BOARD_ADDR_LSM303D, i2c.journal[i].addr);
        TEST_ASSERT_NOT_EQUAL(BOARD_ADDR_L3GD20, i2c.journal[i].addr);
    }
    TEST_ASSERT_TRUE(s.baro_ok);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_every_task_stores_a_sample);
    RUN_TEST(test_accel_waits_for_a_new_sample);
    RUN_TEST(test_missing_devices_only_disable_their_tasks);
    RUN_TEST(test_failed_read_keeps_the_previous_sample);
    RUN_TEST(test_lost_device_is_probed_and_taken_back);
    RUN_TEST(test_occasional_errors_do_not_lose_a_device);
    RUN_TEST(test_dead_barometer_is_lost_too);
    RUN_TEST(test_recovery_skips_the_imu_devices_it_does_not_own);
    return UNITY_END();
}
