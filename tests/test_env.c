/*
 * Env AO (LR5) together with I2cBus on the fake bus: one measurement a second
 * in three short exchanges, periods on the 1 s grid, missed periods after a
 * long stop, loss and return of the BMP180, a measurement dropped on request.
 */
#include <string.h>

#include "board.h"
#include "env.h"
#include "fake_board.h"
#include "i2c_bus.h"
#include "qp_harness.h"
#include "sensor_fixtures.h"
#include "sensors.h"
#include "signals.h"
#include "unity.h"

#define i2c fake_board_i2c

/* What Env handed to the product. */
static struct {
    uint32_t runs, missed, samples, lost, back;
    uint32_t spent[ENV_KIND_COUNT];
    uint8_t last_addr;
    bmp180_data_t air;
} seen;

static void started(void *ctx, uint64_t start_us, uint32_t missed)
{
    (void)ctx;
    (void)start_us;
    seen.runs++;
    seen.missed += missed;
}

static void spent(void *ctx, env_kind_t kind, uint32_t spent_us)
{
    (void)ctx;
    (void)spent_us;
    seen.spent[kind]++;
}

static void sample(void *ctx, const bmp180_data_t *air)
{
    (void)ctx;
    seen.samples++;
    seen.air = *air;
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

static const env_sink_t sink = { started, spent, sample, sensor, NULL };

static fake_i2c_device_t *baro;

static void add_baro(void)
{
    baro = fixture_bmp180(&i2c);
}

static void start(void)
{
    static const QEvt go = QEVT_INITIALIZER(ENV_START_SIG);
    QACTIVE_POST(AO_Env, &go, (void *)0);
    (void)qp_harness_run();
}

void setUp(void)
{
    fake_board_reset();
    qp_harness_reset();
    memset(&seen, 0, sizeof seen);
    I2cBus_ctor(&i2c.bus);
    qp_harness_start(AO_I2cBus, 9U, 8U);
    Env_ctor(AO_I2cBus, &sink);
    qp_harness_start(AO_Env, 5U, 8U);
}

void tearDown(void) {}

/* Nothing touches the bus before the start-up is over. */
static void test_waits_for_the_start(void)
{
    add_baro();
    qp_harness_tick(2 * ENV_PERIOD_MS);
    TEST_ASSERT_EQUAL_size_t(0, i2c.count);
    TEST_ASSERT_EQUAL_UINT32(0, seen.runs);
}

/* Per period: a start, a collect for the temperature, a collect for the
 * pressure. The wait between them is a time event: the other tasks run. */
static void test_every_period_measures_once(void)
{
    add_baro();
    start();
    qp_harness_tick(ENV_PERIOD_MS + 100);
    TEST_ASSERT_EQUAL_UINT32(1, seen.runs);
    TEST_ASSERT_EQUAL_UINT32(1, seen.samples);
    TEST_ASSERT_EQUAL_INT32(150, seen.air.temperature_dc);
    TEST_ASSERT_EQUAL_UINT32(1, seen.spent[ENV_START]);
    TEST_ASSERT_EQUAL_UINT32(2, seen.spent[ENV_COLLECT]);
    /* the init, the start and both collects waited for the bus */
    TEST_ASSERT_EQUAL_UINT32(1 + 1 + 2, seen.spent[ENV_BUS_WAIT]);
    qp_harness_tick(ENV_PERIOD_MS);
    TEST_ASSERT_EQUAL_UINT32(2, seen.samples);
    TEST_ASSERT_EQUAL_UINT32(0, seen.missed);
    TEST_ASSERT_EQUAL_UINT32(0, seen.lost);
}

/* The conversion is not waited for: between the exchanges the bus is free and
 * no exchange happens before the conversion time has passed. */
static void test_the_bus_is_free_while_the_sensor_converts(void)
{
    add_baro();
    start();
    qp_harness_tick(ENV_PERIOD_MS);
    const size_t after_start = i2c.count;
    TEST_ASSERT_TRUE(after_start > 0U);
    qp_harness_tick(2); /* the temperature takes 5 ms */
    TEST_ASSERT_EQUAL_size_t(after_start, i2c.count);
    TEST_ASSERT_EQUAL_UINT32(0, seen.samples);
    qp_harness_tick(60);
    TEST_ASSERT_EQUAL_UINT32(1, seen.samples);
}

/* The camera holds the scheduler: the tick hook keeps counting, nothing runs.
 * One TICK waits in the queue; the periods gone are missed, the grid keeps its
 * phase. */
static void test_a_long_stop_counts_missed_periods(void)
{
    add_baro();
    start();
    qp_harness_tick(ENV_PERIOD_MS + 100);
    TEST_ASSERT_EQUAL_UINT32(1, seen.runs);
    for (int i = 0; i < 3400; i++) {
        fake_board_clock.now_ms++;
        QTIMEEVT_TICK_X(0U, (void *)0); /* no dispatch */
    }
    (void)qp_harness_run();
    qp_harness_tick(100);
    TEST_ASSERT_EQUAL_UINT32(2, seen.runs);
    TEST_ASSERT_EQUAL_UINT32(2, seen.missed); /* the periods at 3 s and 4 s */
    TEST_ASSERT_EQUAL_UINT32(2, seen.samples);
}

/* The BMP180 stops answering: every period fails, lost after three, probed once
 * a second, back when it answers. */
static void test_the_barometer_is_lost_and_comes_back(void)
{
    add_baro();
    start();
    baro->addr = 0x7F; /* NACKs from now on */
    qp_harness_tick(3 * ENV_PERIOD_MS + 100);
    TEST_ASSERT_EQUAL_UINT32(1, seen.lost);
    TEST_ASSERT_EQUAL_UINT8(BOARD_ADDR_BMP180, seen.last_addr);
    TEST_ASSERT_EQUAL_UINT32(0, seen.samples);
    const uint32_t started = seen.spent[ENV_START];
    qp_harness_tick(3 * ENV_PERIOD_MS);
    /* lost: the periods still pass (a run without work, as in LR4), but no
     * measurement starts, only the probes go to the bus */
    TEST_ASSERT_EQUAL_UINT32(started, seen.spent[ENV_START]);
    TEST_ASSERT_EQUAL_UINT32(1, seen.lost);

    baro->addr = BOARD_ADDR_BMP180;
    qp_harness_tick(ENV_RETRY_MS);
    TEST_ASSERT_EQUAL_UINT32(1, seen.back);
    qp_harness_tick(ENV_PERIOD_MS + 100);
    TEST_ASSERT_TRUE(seen.samples > 0U);
}

/* A failure now and then does not lose the device. */
static void test_occasional_failures_do_not_lose_the_barometer(void)
{
    add_baro();
    start();
    for (int period = 0; period < 6; period++) {
        if (period % 2 == 0) {
            fake_i2c_fail_at(&i2c, i2c.count, BUS_ERR_TIMEOUT); /* the start of this period */
        }
        qp_harness_tick(ENV_PERIOD_MS);
    }
    TEST_ASSERT_EQUAL_UINT32(0, seen.lost);
    TEST_ASSERT_TRUE(seen.samples > 0U);
}

/* Missing at boot: no event, as in LR4; it is probed and reported once found. */
static void test_a_barometer_missing_at_boot_is_found_later(void)
{
    start();
    TEST_ASSERT_EQUAL_UINT32(0, seen.lost);
    qp_harness_tick(2 * ENV_PERIOD_MS);
    TEST_ASSERT_EQUAL_UINT32(0, seen.spent[ENV_START]); /* nothing to measure */
    TEST_ASSERT_EQUAL_UINT32(0, seen.samples);

    add_baro();
    qp_harness_tick(ENV_RETRY_MS);
    TEST_ASSERT_EQUAL_UINT32(1, seen.back);
    qp_harness_tick(ENV_PERIOD_MS + 100);
    TEST_ASSERT_TRUE(seen.samples > 0U);
}

/* The self-test talks to the BMP180 too: the measurement in flight is dropped,
 * the next period starts a new one. */
static void test_a_restart_drops_the_running_measurement(void)
{
    add_baro();
    start();
    qp_harness_tick(ENV_PERIOD_MS + 1); /* the start went out */
    TEST_ASSERT_EQUAL_UINT32(1, seen.runs);
    env_restart();
    (void)qp_harness_run();
    qp_harness_tick(100);
    TEST_ASSERT_EQUAL_UINT32(0, seen.samples);
    qp_harness_tick(ENV_PERIOD_MS);
    TEST_ASSERT_EQUAL_UINT32(1, seen.samples);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_waits_for_the_start);
    RUN_TEST(test_every_period_measures_once);
    RUN_TEST(test_the_bus_is_free_while_the_sensor_converts);
    RUN_TEST(test_a_long_stop_counts_missed_periods);
    RUN_TEST(test_the_barometer_is_lost_and_comes_back);
    RUN_TEST(test_occasional_failures_do_not_lose_the_barometer);
    RUN_TEST(test_a_barometer_missing_at_boot_is_found_later);
    RUN_TEST(test_a_restart_drops_the_running_measurement);
    return UNITY_END();
}
