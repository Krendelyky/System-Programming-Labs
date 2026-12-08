#include "fake_i2c.h"
#include "board.h"
#include "l3gd20.h"
#include "unity.h"

static fake_i2c_t i2c;
static fake_i2c_device_t *chip;
static l3gd20_t dev;

void setUp(void)
{
    fake_i2c_init(&i2c);
    chip = fake_i2c_add(&i2c, BOARD_ADDR_L3GD20);
    chip->st_auto_increment = true;
    chip->regs[0x0F] = L3GD20_WHO_AM_I;
}

void tearDown(void) {}

static bus_status_t init(void)
{
    return l3gd20_init(&dev, &i2c.bus, BOARD_ADDR_L3GD20);
}

static void test_raw_to_millidegrees_per_second(void)
{
    TEST_ASSERT_EQUAL_INT32(0, l3gd20_raw_to_mdps(0));
    TEST_ASSERT_EQUAL_INT32(17500, l3gd20_raw_to_mdps(1000));
    TEST_ASSERT_EQUAL_INT32(-17500, l3gd20_raw_to_mdps(-1000));
    TEST_ASSERT_EQUAL_INT32(18, l3gd20_raw_to_mdps(1));
    TEST_ASSERT_EQUAL_INT32(573423, l3gd20_raw_to_mdps(INT16_MAX));
    TEST_ASSERT_EQUAL_INT32(-573440, l3gd20_raw_to_mdps(INT16_MIN));
}

static void test_init_enables_all_axes(void)
{
    TEST_ASSERT_EQUAL(BUS_OK, init());
    TEST_ASSERT_EQUAL_HEX8(0x90, chip->regs[0x23]);
    TEST_ASSERT_EQUAL_HEX8(0x0F, chip->regs[0x20]);
}

static void test_read_is_little_endian_with_auto_increment(void)
{
    static const uint8_t raw[] = { 0xE8, 0x03, 0x18, 0xFC, 0x00, 0x00 };
    fake_i2c_set(chip, 0x28, raw, sizeof raw);
    TEST_ASSERT_EQUAL(BUS_OK, init());

    vec3_t rate;
    TEST_ASSERT_EQUAL(BUS_OK, l3gd20_read_mdps(&dev, &rate));
    TEST_ASSERT_EQUAL_HEX8(0xA8, i2c.journal[i2c.count - 1].reg);
    TEST_ASSERT_EQUAL_INT32(17500, rate.x);
    TEST_ASSERT_EQUAL_INT32(-17500, rate.y);
    TEST_ASSERT_EQUAL_INT32(0, rate.z);
}

/* The stand carries an L3GD20; an L3GD20H (0xD7) has other registers and must not pass. */
static void test_l3gd20h_is_rejected(void)
{
    chip->regs[0x0F] = 0xD7;
    TEST_ASSERT_EQUAL(BUS_ERR_ID, init());
    TEST_ASSERT_EQUAL_HEX8(0xD7, dev.who_am_i);
}

static void test_read_id_is_one_register_read(void)
{
    l3gd20_t bound = { .bus = &i2c.bus, .addr = BOARD_ADDR_L3GD20 };
    uint8_t id = 0;
    TEST_ASSERT_EQUAL(BUS_OK, l3gd20_read_id(&bound, &id));
    TEST_ASSERT_EQUAL_HEX8(0xD4, id);
    TEST_ASSERT_EQUAL(1, i2c.count);
    TEST_ASSERT_EQUAL(I2C_OP_WRITE_READ, i2c.journal[0].op);
    TEST_ASSERT_EQUAL_HEX8(0x0F, i2c.journal[0].reg);
}

static void test_unexpected_id_leaves_device_unconfigured(void)
{
    chip->regs[0x0F] = 0x49;
    TEST_ASSERT_EQUAL(BUS_ERR_ID, init());
    TEST_ASSERT_EQUAL(1, i2c.count);
}

static void test_wrong_address_is_nack(void)
{
    TEST_ASSERT_EQUAL(BUS_ERR_NACK, l3gd20_init(&dev, &i2c.bus, 0x6A));
}

static void test_bus_errors_are_propagated(void)
{
    for (size_t step = 0; step < 4; step++) {
        setUp();
        fake_i2c_fail_at(&i2c, step, BUS_ERR_TIMEOUT);
        bus_status_t st = init();
        if (st == BUS_OK) {
            vec3_t rate;
            st = l3gd20_read_mdps(&dev, &rate);
        }
        TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, st);
        TEST_ASSERT_EQUAL(step + 1, i2c.count);
    }
}

static void test_invalid_arguments(void)
{
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, l3gd20_init(NULL, &i2c.bus, 0x6B));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, l3gd20_read_mdps(&dev, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_raw_to_millidegrees_per_second);
    RUN_TEST(test_init_enables_all_axes);
    RUN_TEST(test_read_is_little_endian_with_auto_increment);
    RUN_TEST(test_l3gd20h_is_rejected);
    RUN_TEST(test_read_id_is_one_register_read);
    RUN_TEST(test_unexpected_id_leaves_device_unconfigured);
    RUN_TEST(test_wrong_address_is_nack);
    RUN_TEST(test_bus_errors_are_propagated);
    RUN_TEST(test_invalid_arguments);
    return UNITY_END();
}
