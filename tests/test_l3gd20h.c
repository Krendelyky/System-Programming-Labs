#include "fake_i2c.h"
#include "l3gd20h.h"
#include "unity.h"

static fake_i2c_t i2c;
static fake_i2c_device_t *chip;
static l3gd20h_t dev;

void setUp(void)
{
    fake_i2c_init(&i2c);
    chip = fake_i2c_add(&i2c, L3GD20H_I2C_ADDR);
    chip->st_auto_increment = true;
    chip->regs[0x0F] = L3GD20H_WHO_AM_I;
}

void tearDown(void) {}

static dev_status_t init(void)
{
    return l3gd20h_init(&dev, &i2c.bus, L3GD20H_I2C_ADDR);
}

static void test_raw_to_millidegrees_per_second(void)
{
    TEST_ASSERT_EQUAL_INT32(0, l3gd20h_raw_to_mdps(0));
    TEST_ASSERT_EQUAL_INT32(8750, l3gd20h_raw_to_mdps(1000));
    TEST_ASSERT_EQUAL_INT32(-8750, l3gd20h_raw_to_mdps(-1000));
    TEST_ASSERT_EQUAL_INT32(9, l3gd20h_raw_to_mdps(1));
    TEST_ASSERT_EQUAL_INT32(286711, l3gd20h_raw_to_mdps(INT16_MAX));
    TEST_ASSERT_EQUAL_INT32(-286720, l3gd20h_raw_to_mdps(INT16_MIN));
}

static void test_init_enables_all_axes(void)
{
    TEST_ASSERT_EQUAL(DEV_OK, init());
    TEST_ASSERT_EQUAL_HEX8(0x80, chip->regs[0x23]);
    TEST_ASSERT_EQUAL_HEX8(0x0F, chip->regs[0x20]);
}

static void test_read_is_little_endian_with_auto_increment(void)
{
    static const uint8_t raw[] = { 0xE8, 0x03, 0x18, 0xFC, 0x00, 0x00 };
    fake_i2c_set(chip, 0x28, raw, sizeof raw);
    TEST_ASSERT_EQUAL(DEV_OK, init());

    vec3_t rate;
    TEST_ASSERT_EQUAL(DEV_OK, l3gd20h_read_mdps(&dev, &rate));
    TEST_ASSERT_EQUAL_HEX8(0xA8, i2c.journal[i2c.count - 1].reg);
    TEST_ASSERT_EQUAL_INT32(8750, rate.x);
    TEST_ASSERT_EQUAL_INT32(-8750, rate.y);
    TEST_ASSERT_EQUAL_INT32(0, rate.z);
}

static void test_older_l3gd20_is_accepted(void)
{
    chip->regs[0x0F] = L3GD20_WHO_AM_I;
    TEST_ASSERT_EQUAL(DEV_OK, init());
    TEST_ASSERT_EQUAL_HEX8(0xD4, dev.who_am_i);
}

static void test_unexpected_id_leaves_device_unconfigured(void)
{
    chip->regs[0x0F] = 0x49;
    TEST_ASSERT_EQUAL(DEV_ERR_ID, init());
    TEST_ASSERT_EQUAL(1, i2c.count);
}

static void test_wrong_address_is_nack(void)
{
    TEST_ASSERT_EQUAL(DEV_ERR_NACK, l3gd20h_init(&dev, &i2c.bus, 0x6A));
}

static void test_bus_errors_are_propagated(void)
{
    for (size_t step = 0; step < 4; step++) {
        setUp();
        fake_i2c_fail_at(&i2c, step, DEV_ERR_TIMEOUT);
        dev_status_t st = init();
        if (st == DEV_OK) {
            vec3_t rate;
            st = l3gd20h_read_mdps(&dev, &rate);
        }
        TEST_ASSERT_EQUAL(DEV_ERR_TIMEOUT, st);
        TEST_ASSERT_EQUAL(step + 1, i2c.count);
    }
}

static void test_invalid_arguments(void)
{
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, l3gd20h_init(NULL, &i2c.bus, 0x6B));
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, l3gd20h_read_mdps(&dev, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_raw_to_millidegrees_per_second);
    RUN_TEST(test_init_enables_all_axes);
    RUN_TEST(test_read_is_little_endian_with_auto_increment);
    RUN_TEST(test_older_l3gd20_is_accepted);
    RUN_TEST(test_unexpected_id_leaves_device_unconfigured);
    RUN_TEST(test_wrong_address_is_nack);
    RUN_TEST(test_bus_errors_are_propagated);
    RUN_TEST(test_invalid_arguments);
    return UNITY_END();
}
