/*
 * Imu AO (LR5) together with I2cBus on the fake bus: periods on the 10 ms
 * grid, missed periods after a long stop, loss and return of a device.
 */
#include <string.h>

#include "board.h"
#include "fake_board.h"
#include "i2c_bus.h"
#include "imu.h"
#include "qp_harness.h"
#include "qp_spy.h"
#include "sensors.h"
#include "signals.h"
#include "unity.h"

#define i2c fake_board_i2c

/* The measurement counters Imu keeps, and what it published (qp_spy). */
static struct {
    uint32_t runs[IMU_KIND_COUNT], missed[IMU_KIND_COUNT], spent[IMU_KIND_COUNT];
} seen;

static void started(void *ctx, imu_kind_t kind, uint64_t start_us, uint32_t missed, bool ran)
{
    (void)ctx;
    (void)start_us;
    (void)ran;
    seen.runs[kind]++;
    seen.missed[kind] += missed;
}

static void spent(void *ctx, imu_kind_t kind, uint32_t spent_us)
{
    (void)ctx;
    (void)spent_us;
    seen.spent[kind]++;
}

static const imu_meter_t meter = { started, spent, NULL };

static fake_i2c_device_t *acc, *gyro;

static void add_devices(void)
{
    acc = fake_i2c_add(&i2c, BOARD_ADDR_LSM303D);
    acc->st_auto_increment = true;
    acc->regs[0x0F] = LSM303D_WHO_AM_I;
    static const uint8_t one_g_on_z[] = { 0x00, 0x00, 0x00, 0x00, 0x02, 0x10 };
    fake_i2c_set(acc, 0x28, one_g_on_z, sizeof one_g_on_z);
    acc->regs[0x27] = 0x08; /* STATUS_A: always a new sample */
    gyro = fake_i2c_add(&i2c, BOARD_ADDR_L3GD20);
    gyro->st_auto_increment = true;
    gyro->regs[0x0F] = L3GD20_WHO_AM_I;
}

static void start(void)
{
    static const QEvt go = QEVT_INITIALIZER(IMU_START_SIG);
    QACTIVE_POST(AO_Imu, &go, (void *)0);
    (void)qp_harness_run();
}

void setUp(void)
{
    fake_board_reset();
    qp_harness_reset();
    memset(&seen, 0, sizeof seen);
    I2cBus_ctor(&i2c.bus, NULL);
    qp_harness_start(AO_I2cBus, 9U, 8U);
    Imu_ctor(AO_I2cBus, &meter);
    qp_harness_start(AO_Imu, 8U, 8U);
    qp_spy_start(1U);
}

void tearDown(void) {}

/* Nothing touches the bus before the start-up is over. */
static void test_waits_for_the_start(void)
{
    add_devices();
    qp_harness_tick(50);
    TEST_ASSERT_EQUAL_size_t(0, i2c.count);
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.imu);
}

static void test_every_period_reads_accel_and_gyro(void)
{
    add_devices();
    start();
    qp_harness_tick(100); /* ten periods */
    TEST_ASSERT_EQUAL_UINT32(10, seen.runs[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(10, qp_spy.accel);
    TEST_ASSERT_EQUAL_UINT32(10, qp_spy.gyro);
    TEST_ASSERT_EQUAL_UINT32(1, qp_spy.mag); /* every 160 ms */
    TEST_ASSERT_EQUAL_UINT32(10, qp_spy.imu);
    TEST_ASSERT_EQUAL_UINT32(0, seen.missed[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_INT32(1000, qp_spy.last_imu.accel_mg.z);
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.lost);
    /* every read and both inits waited for the bus */
    TEST_ASSERT_EQUAL_UINT32(10 + 10 + 1 + 2, seen.spent[IMU_BUS_WAIT]);
}

/* The camera holds the scheduler for 0.39 s: the tick hook keeps counting,
 * nothing runs. One TICK waits in the queue, not 39; the periods gone are
 * missed, the grid keeps its phase. */
static void test_a_long_stop_counts_missed_periods(void)
{
    add_devices();
    start();
    qp_harness_tick(10);
    TEST_ASSERT_EQUAL_UINT32(1, seen.runs[IMU_ACCEL]);
    for (int i = 0; i < 390; i++) {
        fake_board_clock.now_ms++;
        QTIMEEVT_TICK_X(0U, (void *)0); /* no dispatch: the scheduler is held */
    }
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT32(2, seen.runs[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(38, seen.missed[IMU_ACCEL]);
    qp_harness_tick(10);
    TEST_ASSERT_EQUAL_UINT32(3, seen.runs[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(38, seen.missed[IMU_ACCEL]);
}

/* The accelerometer stops answering: lost after three periods, probed once a
 * second, back when it answers. The gyro keeps reading meanwhile. */
static void test_a_device_is_lost_and_comes_back(void)
{
    add_devices();
    start();
    acc->addr = 0x7F; /* the LSM303D NACKs from now on */
    qp_harness_tick(30);
    TEST_ASSERT_EQUAL_UINT32(1, qp_spy.lost);
    TEST_ASSERT_EQUAL_UINT8(BOARD_ADDR_LSM303D, qp_spy.last_sensor.addr7);
    const uint32_t accel_runs = seen.spent[IMU_ACCEL];
    const uint32_t gyro_samples = qp_spy.gyro;
    qp_harness_tick(500);
    TEST_ASSERT_EQUAL_UINT32(accel_runs, seen.spent[IMU_ACCEL]);
    TEST_ASSERT_TRUE(qp_spy.gyro > gyro_samples);

    acc->addr = BOARD_ADDR_LSM303D;
    qp_harness_tick(IMU_RETRY_MS);
    TEST_ASSERT_EQUAL_UINT32(1, qp_spy.back);
    qp_harness_tick(20);
    TEST_ASSERT_TRUE(seen.spent[IMU_ACCEL] > accel_runs);
}

/* Neither device answers: lost state. The periods go on without reads, as the
 * LR4 task did, and only the probes touch the bus; with no reading there is
 * nothing to publish. */
static void test_without_devices_periods_go_on_without_reads(void)
{
    start(); /* both inits NACK: lost, and no event for a device missing at boot */
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.lost);
    const size_t exchanges = i2c.count;
    qp_harness_tick(IMU_RETRY_MS - 10U); /* up to the next probe */
    TEST_ASSERT_EQUAL_UINT32((IMU_RETRY_MS - 10U) / 10U, seen.runs[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(0, seen.missed[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(0, seen.spent[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.imu);
    TEST_ASSERT_EQUAL_size_t(exchanges, i2c.count);

    add_devices();
    qp_harness_tick(IMU_RETRY_MS);
    TEST_ASSERT_EQUAL_UINT32(2, qp_spy.back);
    TEST_ASSERT_TRUE(qp_spy.imu > 0U); /* periods read again since the probe */
}

/* A stale accelerometer sample is a run without work, as in LR4. */
static void test_a_stale_accel_sample_is_no_work(void)
{
    add_devices();
    start();
    acc->regs[0x27] = 0x00; /* STATUS_A: nothing new */
    qp_harness_tick(10);
    TEST_ASSERT_EQUAL_UINT32(1, seen.runs[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.accel);
    TEST_ASSERT_EQUAL_UINT32(1, qp_spy.gyro);
}

/* Both devices fail and come back (the stand test of GY-89 unplugged): every
 * period is still counted, nothing goes to missed. */
static void test_a_failure_keeps_the_period(void)
{
    add_devices();
    start();
    acc->addr = 0x7E;
    gyro->addr = 0x7F; /* the whole GY-89 is gone */
    qp_harness_tick(1500);
    TEST_ASSERT_EQUAL_UINT32(2, qp_spy.lost);
    acc->addr = BOARD_ADDR_LSM303D;
    gyro->addr = BOARD_ADDR_L3GD20;
    qp_harness_tick(1000);
    TEST_ASSERT_EQUAL_UINT32(2, qp_spy.back);
    TEST_ASSERT_EQUAL_UINT32(250, seen.runs[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(0, seen.missed[IMU_ACCEL]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_waits_for_the_start);
    RUN_TEST(test_every_period_reads_accel_and_gyro);
    RUN_TEST(test_a_long_stop_counts_missed_periods);
    RUN_TEST(test_a_device_is_lost_and_comes_back);
    RUN_TEST(test_without_devices_periods_go_on_without_reads);
    RUN_TEST(test_a_failure_keeps_the_period);
    RUN_TEST(test_a_stale_accel_sample_is_no_work);
    return UNITY_END();
}
