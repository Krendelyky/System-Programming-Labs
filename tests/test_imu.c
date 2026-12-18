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
#include "sensors.h"
#include "signals.h"
#include "unity.h"

#define i2c fake_board_i2c

/* What Imu handed to the product. */
static struct {
    uint32_t runs[IMU_KIND_COUNT], missed[IMU_KIND_COUNT], spent[IMU_KIND_COUNT];
    uint32_t samples[IMU_KIND_COUNT], cycles, lost, back;
    uint8_t last_addr;
    vec3_t accel;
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

static void sample(void *ctx, imu_kind_t kind, const vec3_t *v)
{
    (void)ctx;
    seen.samples[kind]++;
    if (kind == IMU_ACCEL) {
        seen.accel = *v;
    }
}

static void cycle(void *ctx)
{
    (void)ctx;
    seen.cycles++;
}

static void sensor(void *ctx, uint8_t addr7, bool lost)
{
    (void)ctx;
    seen.last_addr = addr7;
    if (lost) {
        seen.lost++;
    } else {
        seen.back++;
    }
}

static const imu_sink_t sink = { started, spent, sample, cycle, sensor, NULL };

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
    I2cBus_ctor(&i2c.bus);
    qp_harness_start(AO_I2cBus, 9U, 8U);
    Imu_ctor(AO_I2cBus, &sink);
    qp_harness_start(AO_Imu, 8U, 8U);
}

void tearDown(void) {}

/* Nothing touches the bus before the start-up is over. */
static void test_waits_for_the_start(void)
{
    add_devices();
    qp_harness_tick(50);
    TEST_ASSERT_EQUAL_size_t(0, i2c.count);
    TEST_ASSERT_EQUAL_UINT32(0, seen.cycles);
}

static void test_every_period_reads_accel_and_gyro(void)
{
    add_devices();
    start();
    qp_harness_tick(100); /* ten periods */
    TEST_ASSERT_EQUAL_UINT32(10, seen.runs[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(10, seen.samples[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(10, seen.samples[IMU_GYRO]);
    TEST_ASSERT_EQUAL_UINT32(1, seen.samples[IMU_MAG]); /* every 160 ms */
    TEST_ASSERT_EQUAL_UINT32(10, seen.cycles);
    TEST_ASSERT_EQUAL_UINT32(0, seen.missed[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_INT32(1000, seen.accel.z);
    TEST_ASSERT_EQUAL_UINT32(0, seen.lost);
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
    TEST_ASSERT_EQUAL_UINT32(1, seen.lost);
    TEST_ASSERT_EQUAL_UINT8(BOARD_ADDR_LSM303D, seen.last_addr);
    const uint32_t accel_runs = seen.spent[IMU_ACCEL];
    const uint32_t gyro_samples = seen.samples[IMU_GYRO];
    qp_harness_tick(500);
    TEST_ASSERT_EQUAL_UINT32(accel_runs, seen.spent[IMU_ACCEL]);
    TEST_ASSERT_TRUE(seen.samples[IMU_GYRO] > gyro_samples);

    acc->addr = BOARD_ADDR_LSM303D;
    qp_harness_tick(IMU_RETRY_MS);
    TEST_ASSERT_EQUAL_UINT32(1, seen.back);
    qp_harness_tick(20);
    TEST_ASSERT_TRUE(seen.spent[IMU_ACCEL] > accel_runs);
}

/* Neither device answers: lost state. The periods go on without reads, as the
 * LR4 task did, and only the probes touch the bus. */
static void test_without_devices_periods_go_on_without_reads(void)
{
    start(); /* both inits NACK: lost, and no event for a device missing at boot */
    TEST_ASSERT_EQUAL_UINT32(0, seen.lost);
    const size_t exchanges = i2c.count;
    qp_harness_tick(200);
    TEST_ASSERT_EQUAL_UINT32(20, seen.runs[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(0, seen.missed[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(0, seen.spent[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(20, seen.cycles); /* the detectors still run */
    TEST_ASSERT_EQUAL_size_t(exchanges, i2c.count);

    add_devices();
    qp_harness_tick(IMU_RETRY_MS);
    TEST_ASSERT_EQUAL_UINT32(2, seen.back);
    TEST_ASSERT_TRUE(seen.cycles > 0U); /* periods run again since the probe */
}

/* A stale accelerometer sample is a run without work, as in LR4. */
static void test_a_stale_accel_sample_is_no_work(void)
{
    add_devices();
    start();
    acc->regs[0x27] = 0x00; /* STATUS_A: nothing new */
    qp_harness_tick(10);
    TEST_ASSERT_EQUAL_UINT32(1, seen.runs[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(0, seen.samples[IMU_ACCEL]);
    TEST_ASSERT_EQUAL_UINT32(1, seen.samples[IMU_GYRO]);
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
    TEST_ASSERT_EQUAL_UINT32(2, seen.lost);
    acc->addr = BOARD_ADDR_LSM303D;
    gyro->addr = BOARD_ADDR_L3GD20;
    qp_harness_tick(1000);
    TEST_ASSERT_EQUAL_UINT32(2, seen.back);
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
