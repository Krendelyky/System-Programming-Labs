#include "fake_i2c.h"
#include "board.h"
#include "lsm303d.h"
#include "unity.h"

static fake_i2c_t i2c;
static fake_i2c_device_t *chip;
static lsm303d_t dev;

void setUp(void)
{
    fake_i2c_init(&i2c);
    chip = fake_i2c_add(&i2c, BOARD_ADDR_LSM303D);
    chip->st_auto_increment = true;
    chip->regs[0x0F] = LSM303D_WHO_AM_I;
}

void tearDown(void) {}

static bus_status_t init(void)
{
    return lsm303d_init(&dev, &i2c.bus, BOARD_ADDR_LSM303D);
}

static void test_raw_to_milli_g(void)
{
    TEST_ASSERT_EQUAL_INT32(0, lsm303d_raw_to_mg(0));
    TEST_ASSERT_EQUAL_INT32(1000, lsm303d_raw_to_mg(16393));
    TEST_ASSERT_EQUAL_INT32(-1000, lsm303d_raw_to_mg(-16393));
    TEST_ASSERT_EQUAL_INT32(-1999, lsm303d_raw_to_mg(INT16_MIN));
}

static void test_raw_to_milligauss(void)
{
    TEST_ASSERT_EQUAL_INT32(1000, lsm303d_raw_to_mgauss(12500));
    TEST_ASSERT_EQUAL_INT32(-1000, lsm303d_raw_to_mgauss(-12500));
    TEST_ASSERT_EQUAL_INT32(2621, lsm303d_raw_to_mgauss(INT16_MAX));
}

static void test_init_configures_both_sensors(void)
{
    TEST_ASSERT_EQUAL(BUS_OK, init());
    TEST_ASSERT_EQUAL_HEX8(0x5F, chip->regs[0x20]);
    TEST_ASSERT_EQUAL_HEX8(0x00, chip->regs[0x21]);
    TEST_ASSERT_EQUAL_HEX8(0x64, chip->regs[0x24]);
    TEST_ASSERT_EQUAL_HEX8(0x00, chip->regs[0x25]);
    TEST_ASSERT_EQUAL_HEX8(0x00, chip->regs[0x26]);
}

static void test_reads_acceleration_and_field(void)
{
    /* x = +1 g, y = -1 g, z = 0 */
    static const uint8_t accel[] = { 0x09, 0x40, 0xF7, 0xBF, 0x00, 0x00 };
    /* x = 1000 mG, y = -1000 mG, z = 0 */
    static const uint8_t mag[] = { 0xD4, 0x30, 0x2C, 0xCF, 0x00, 0x00 };
    fake_i2c_set(chip, 0x28, accel, sizeof accel);
    fake_i2c_set(chip, 0x08, mag, sizeof mag);
    TEST_ASSERT_EQUAL(BUS_OK, init());

    vec3_t a, m;
    TEST_ASSERT_EQUAL(BUS_OK, lsm303d_read_accel_mg(&dev, &a));
    TEST_ASSERT_EQUAL_HEX8(0xA8, i2c.journal[i2c.count - 1].reg);
    TEST_ASSERT_EQUAL(BUS_OK, lsm303d_read_mag_mgauss(&dev, &m));
    TEST_ASSERT_EQUAL_HEX8(0x88, i2c.journal[i2c.count - 1].reg);

    TEST_ASSERT_EQUAL_INT32(1000, a.x);
    TEST_ASSERT_EQUAL_INT32(-1000, a.y);
    TEST_ASSERT_EQUAL_INT32(0, a.z);
    TEST_ASSERT_EQUAL_INT32(1000, m.x);
    TEST_ASSERT_EQUAL_INT32(-1000, m.y);
    TEST_ASSERT_EQUAL_INT32(0, m.z);
}

static void test_unexpected_id_leaves_device_unconfigured(void)
{
    chip->regs[0x0F] = 0x33; /* LSM303AGR */
    TEST_ASSERT_EQUAL(BUS_ERR_ID, init());
    TEST_ASSERT_EQUAL(1, i2c.count);
}

static void test_read_id_is_one_register_read(void)
{
    lsm303d_t bound = { .bus = &i2c.bus, .addr = BOARD_ADDR_LSM303D };
    uint8_t id = 0;
    TEST_ASSERT_EQUAL(BUS_OK, lsm303d_read_id(&bound, &id));
    TEST_ASSERT_EQUAL_HEX8(0x49, id);
    TEST_ASSERT_EQUAL(1, i2c.count);
    TEST_ASSERT_EQUAL(I2C_OP_WRITE_READ, i2c.journal[0].op);
    TEST_ASSERT_EQUAL_HEX8(0x0F, i2c.journal[0].reg);
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, lsm303d_read_id(&bound, NULL));
}

static void test_wrong_address_is_nack(void)
{
    TEST_ASSERT_EQUAL(BUS_ERR_NACK, lsm303d_init(&dev, &i2c.bus, 0x1E));
}

static void test_bus_errors_are_propagated(void)
{
    /* ID read, five register writes, one data read */
    for (size_t step = 0; step < 7; step++) {
        setUp();
        fake_i2c_fail_at(&i2c, step, BUS_ERR_TIMEOUT);
        bus_status_t st = init();
        if (st == BUS_OK) {
            vec3_t a;
            st = lsm303d_read_accel_mg(&dev, &a);
        }
        TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, st);
        TEST_ASSERT_EQUAL(step + 1, i2c.count);
    }
}

static void test_invalid_arguments(void)
{
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, lsm303d_init(NULL, &i2c.bus, 0x1D));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, lsm303d_read_accel_mg(&dev, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_raw_to_milli_g);
    RUN_TEST(test_raw_to_milligauss);
    RUN_TEST(test_init_configures_both_sensors);
    RUN_TEST(test_reads_acceleration_and_field);
    RUN_TEST(test_unexpected_id_leaves_device_unconfigured);
    RUN_TEST(test_read_id_is_one_register_read);
    RUN_TEST(test_wrong_address_is_nack);
    RUN_TEST(test_bus_errors_are_propagated);
    RUN_TEST(test_invalid_arguments);
    return UNITY_END();
}
