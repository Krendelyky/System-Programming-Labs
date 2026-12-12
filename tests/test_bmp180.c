#include "bmp180.h"
#include "board.h"
#include "fake_clock.h"
#include "fake_i2c.h"
#include "sensor_fixtures.h"
#include "unity.h"

static fake_i2c_t i2c;
static fake_clock_t clk;
static fake_i2c_device_t *chip;
static bmp180_t dev;

void setUp(void)
{
    fake_i2c_init(&i2c);
    fake_clock_init(&clk);
    chip = fixture_bmp180(&i2c);
}

void tearDown(void) {}

static bus_status_t init(bmp180_oss_t oss)
{
    bus_status_t st = bmp180_init(&dev, &i2c.bus, BOARD_ADDR_BMP180, &clk.clock);
    dev.oss = oss;
    return st;
}

/* Datasheet example: UT = 27898, UP = 23843 -> 15.0 degC, 69964 Pa. */
static void test_compensation_matches_datasheet_example(void)
{
    const bmp180_calib_t calib = {
        .ac1 = 408, .ac2 = -72, .ac3 = -14383, .ac4 = 32741, .ac5 = 32757, .ac6 = 23153,
        .b1 = 6190, .b2 = 4, .mb = -32768, .mc = -8711, .md = 2868,
    };
    bmp180_data_t data;
    TEST_ASSERT_EQUAL(BUS_OK,
                      bmp180_compensate(&calib, BMP180_OSS_SINGLE, 27898, 23843, &data));
    TEST_ASSERT_EQUAL_INT32(150, data.temperature_dc);
    TEST_ASSERT_EQUAL_INT32(69964, data.pressure_pa);
}

static void test_init_reads_id_then_calibration(void)
{
    TEST_ASSERT_EQUAL(BUS_OK, init(BMP180_OSS_SINGLE));

    TEST_ASSERT_EQUAL(2, i2c.count);
    TEST_ASSERT_EQUAL_HEX8(0xD0, i2c.journal[0].reg);
    TEST_ASSERT_EQUAL_HEX8(0xAA, i2c.journal[1].reg);
    TEST_ASSERT_EQUAL(22, i2c.journal[1].len);
    TEST_ASSERT_EQUAL_INT16(-14383, dev.calib.ac3);
    TEST_ASSERT_EQUAL_UINT16(32741, dev.calib.ac4);
    TEST_ASSERT_EQUAL_INT16(-32768, dev.calib.mb);
}

static void test_measure_converts_raw_bytes_to_physical_units(void)
{
    TEST_ASSERT_EQUAL(BUS_OK, init(BMP180_OSS_SINGLE));
    i2c.count = 0;

    bmp180_data_t data;
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_measure(&dev, &data));
    TEST_ASSERT_EQUAL_INT32(150, data.temperature_dc);
    TEST_ASSERT_EQUAL_INT32(69964, data.pressure_pa);

    static const uint8_t start_temperature[] = { 0xF4, 0x2E };
    static const uint8_t start_pressure[] = { 0xF4, 0x34 };
    TEST_ASSERT_EQUAL(4, i2c.count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(start_temperature, i2c.journal[0].data, 2);
    TEST_ASSERT_EQUAL(2, i2c.journal[1].len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(start_pressure, i2c.journal[2].data, 2);
    TEST_ASSERT_EQUAL(3, i2c.journal[3].len);
    TEST_ASSERT_EQUAL_UINT32(10, clk.total_ms); /* 5 ms + 5 ms */
}

static void test_oversampling_changes_command_delay_and_shift(void)
{
    TEST_ASSERT_EQUAL(BUS_OK, init(BMP180_OSS_8));
    i2c.count = 0;

    bmp180_data_t measured;
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_measure(&dev, &measured));
    TEST_ASSERT_EQUAL_HEX8(0xF4, i2c.journal[2].data[1]);
    TEST_ASSERT_EQUAL_UINT32(31, clk.total_ms); /* 5 ms + 26 ms */

    /* Bytes 5D 23 00 read at oss 3 give UP = 0x5D2300 >> 5. */
    bmp180_data_t expected;
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_compensate(&dev.calib, BMP180_OSS_8, 27898,
                                                0x5D2300 >> 5, &expected));
    TEST_ASSERT_EQUAL_INT32(expected.pressure_pa, measured.pressure_pa);
}

static void test_unexpected_id(void)
{
    chip->regs[0xD0] = 0x58; /* BMP280 */
    TEST_ASSERT_EQUAL(BUS_ERR_ID, init(BMP180_OSS_SINGLE));
    TEST_ASSERT_EQUAL_HEX8(0x58, dev.chip_id);
    TEST_ASSERT_EQUAL(1, i2c.count);
}

static void test_missing_device_is_nack(void)
{
    chip->addr = 0x10;
    TEST_ASSERT_EQUAL(BUS_ERR_NACK, init(BMP180_OSS_SINGLE));
}

static void test_init_propagates_every_bus_error(void)
{
    for (size_t step = 0; step < 2; step++) {
        setUp();
        fake_i2c_fail_at(&i2c, step, BUS_ERR_TIMEOUT);
        TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, init(BMP180_OSS_SINGLE));
        TEST_ASSERT_EQUAL(step + 1, i2c.count);
    }
}

static void test_measure_stops_at_first_bus_error(void)
{
    for (size_t step = 0; step < 4; step++) {
        setUp();
        TEST_ASSERT_EQUAL(BUS_OK, init(BMP180_OSS_SINGLE));
        i2c.count = 0;
        fake_i2c_fail_at(&i2c, step, BUS_ERR_NACK);

        bmp180_data_t data;
        TEST_ASSERT_EQUAL(BUS_ERR_NACK, bmp180_measure(&dev, &data));
        TEST_ASSERT_EQUAL(step + 1, i2c.count);
    }
}

static void test_blank_calibration_is_rejected(void)
{
    chip->regs[0xB0] = 0xFF;
    chip->regs[0xB1] = 0xFF;
    TEST_ASSERT_EQUAL(BUS_ERR_DATA, init(BMP180_OSS_SINGLE));
}

static void test_compensation_refuses_to_divide_by_zero(void)
{
    bmp180_data_t data;
    bmp180_calib_t calib = { 0 }; /* x1 + md == 0 */
    TEST_ASSERT_EQUAL(BUS_ERR_DATA,
                      bmp180_compensate(&calib, BMP180_OSS_SINGLE, 0, 0, &data));
    calib.md = 1; /* ac4 == 0 makes b4 zero */
    TEST_ASSERT_EQUAL(BUS_ERR_DATA,
                      bmp180_compensate(&calib, BMP180_OSS_SINGLE, 0, 0, &data));
}

static void test_invalid_arguments(void)
{
    bmp180_data_t data;
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, bmp180_init(NULL, &i2c.bus, BOARD_ADDR_BMP180, &clk.clock));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, bmp180_init(&dev, &i2c.bus, BOARD_ADDR_BMP180, NULL));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, bmp180_read_id(&dev, NULL));
    TEST_ASSERT_EQUAL(BUS_OK, init((bmp180_oss_t)4));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, bmp180_measure(&dev, &data));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, bmp180_compensate(NULL, 0, 0, 0, &data));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, bmp180_compensate(&dev.calib, (bmp180_oss_t)4, 0, 0, &data));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, bmp180_measure(&dev, NULL));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, bmp180_compensate(NULL, 0, 0, 0, &data));
}

/* The same datasheet example without blocking: no delay, no early bus access. */
static void test_start_and_poll_without_waiting(void)
{
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_init(&dev, &i2c.bus, BOARD_ADDR_BMP180, &clk.clock));
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_start(&dev));
    const size_t after_start = i2c.count;

    bmp180_data_t data = { 0 };
    bool done = true;
    clk.now_ms += 5; /* not yet: the conversion needs more than 5 ms of ticks */
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_poll(&dev, &data, &done));
    TEST_ASSERT_FALSE(done);
    TEST_ASSERT_EQUAL(after_start, i2c.count);

    clk.now_ms += 1;
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_poll(&dev, &data, &done));
    TEST_ASSERT_FALSE(done);
    TEST_ASSERT_EQUAL(BMP180_PRESSURE, dev.phase);

    clk.now_ms += 6;
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_poll(&dev, &data, &done));
    TEST_ASSERT_TRUE(done);
    TEST_ASSERT_EQUAL_INT32(150, data.temperature_dc);
    TEST_ASSERT_EQUAL_INT32(69964, data.pressure_pa);
    TEST_ASSERT_EQUAL_UINT32(0, clk.total_ms);
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, bmp180_poll(&dev, &data, &done)); /* idle again */
}

/* A task can sleep until the poll has something to read (LR4). */
static void test_remaining_time_of_a_conversion(void)
{
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_init(&dev, &i2c.bus, BOARD_ADDR_BMP180, &clk.clock));
    TEST_ASSERT_EQUAL_UINT32(0, bmp180_remaining_ms(&dev)); /* idle */
    TEST_ASSERT_EQUAL_UINT32(0, bmp180_remaining_ms(NULL));
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_start(&dev));
    TEST_ASSERT_EQUAL_UINT32(6, bmp180_remaining_ms(&dev));
    clk.now_ms += 5;
    TEST_ASSERT_EQUAL_UINT32(1, bmp180_remaining_ms(&dev));
    clk.now_ms += 1;
    TEST_ASSERT_EQUAL_UINT32(0, bmp180_remaining_ms(&dev));
    bmp180_data_t data;
    bool done = true;
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_poll(&dev, &data, &done));
    TEST_ASSERT_EQUAL(BMP180_PRESSURE, dev.phase);
    TEST_ASSERT_EQUAL_UINT32(6, bmp180_remaining_ms(&dev));
}

static void test_bus_error_aborts_a_started_measurement(void)
{
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_init(&dev, &i2c.bus, BOARD_ADDR_BMP180, &clk.clock));
    fake_i2c_fail_at(&i2c, i2c.count, BUS_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, bmp180_start(&dev));
    TEST_ASSERT_EQUAL(BMP180_IDLE, dev.phase);

    /* The temperature read, the pressure command, the pressure read. */
    for (size_t step = 0; step < 3; step++) {
        i2c.fail_index = (size_t)-1;
        TEST_ASSERT_EQUAL(BUS_OK, bmp180_start(&dev));
        fake_i2c_fail_at(&i2c, i2c.count + step, BUS_ERR_NACK);
        bmp180_data_t data;
        bool done = false;
        bus_status_t st = BUS_OK;
        for (int i = 0; i < 2 && st == BUS_OK; i++) {
            clk.now_ms += 30;
            st = bmp180_poll(&dev, &data, &done);
        }
        TEST_ASSERT_EQUAL(BUS_ERR_NACK, st);
        TEST_ASSERT_FALSE(done);
        TEST_ASSERT_EQUAL(BMP180_IDLE, dev.phase);
    }
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, bmp180_start(NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_compensation_matches_datasheet_example);
    RUN_TEST(test_init_reads_id_then_calibration);
    RUN_TEST(test_measure_converts_raw_bytes_to_physical_units);
    RUN_TEST(test_oversampling_changes_command_delay_and_shift);
    RUN_TEST(test_start_and_poll_without_waiting);
    RUN_TEST(test_remaining_time_of_a_conversion);
    RUN_TEST(test_bus_error_aborts_a_started_measurement);
    RUN_TEST(test_unexpected_id);
    RUN_TEST(test_missing_device_is_nack);
    RUN_TEST(test_init_propagates_every_bus_error);
    RUN_TEST(test_measure_stops_at_first_bus_error);
    RUN_TEST(test_blank_calibration_is_rejected);
    RUN_TEST(test_compensation_refuses_to_divide_by_zero);
    RUN_TEST(test_invalid_arguments);
    return UNITY_END();
}
