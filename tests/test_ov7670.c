#include "fake_i2c.h"
#include "ov7670.h"
#include "unity.h"

static fake_i2c_t i2c;
static fake_i2c_device_t *chip;
static ov7670_t dev;

void setUp(void)
{
    fake_i2c_init(&i2c);
    chip = fake_i2c_add(&i2c, OV7670_SCCB_ADDR);
    chip->regs[0x0A] = 0x76;
    chip->regs[0x0B] = 0x73;
}

void tearDown(void) {}

/* SCCB: no repeated START, so read_reg must never be used. */
static void test_identification_uses_two_phase_reads(void)
{
    TEST_ASSERT_EQUAL(DEV_OK, ov7670_init(&dev, &i2c.bus));
    TEST_ASSERT_EQUAL_HEX8(0x76, dev.pid);
    TEST_ASSERT_EQUAL_HEX8(0x73, dev.ver);

    TEST_ASSERT_EQUAL(4, i2c.count);
    for (size_t i = 0; i < 4; i += 2) {
        TEST_ASSERT_EQUAL(I2C_OP_WRITE, i2c.journal[i].op);
        TEST_ASSERT_EQUAL(1, i2c.journal[i].len);
        TEST_ASSERT_EQUAL(I2C_OP_READ, i2c.journal[i + 1].op);
    }
    TEST_ASSERT_EQUAL_HEX8(0x0A, i2c.journal[0].data[0]);
    TEST_ASSERT_EQUAL_HEX8(0x0B, i2c.journal[2].data[0]);
}

static void test_unexpected_id(void)
{
    chip->regs[0x0A] = 0x26; /* OV2640 */
    TEST_ASSERT_EQUAL(DEV_ERR_ID, ov7670_init(&dev, &i2c.bus));
    TEST_ASSERT_EQUAL_HEX8(0x26, dev.pid);
}

static void test_silent_camera_is_nack(void)
{
    chip->addr = 0x30; /* e.g. XCLK not running */
    TEST_ASSERT_EQUAL(DEV_ERR_NACK, ov7670_init(&dev, &i2c.bus));
    TEST_ASSERT_EQUAL(1, i2c.count);
}

static void test_bus_errors_are_propagated(void)
{
    for (size_t step = 0; step < 4; step++) {
        setUp();
        fake_i2c_fail_at(&i2c, step, DEV_ERR_TIMEOUT);
        TEST_ASSERT_EQUAL(DEV_ERR_TIMEOUT, ov7670_init(&dev, &i2c.bus));
        TEST_ASSERT_EQUAL(step + 1, i2c.count);
    }
}

static void test_invalid_arguments(void)
{
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, ov7670_init(NULL, &i2c.bus));
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, ov7670_read_reg(&dev, 0x0A, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_identification_uses_two_phase_reads);
    RUN_TEST(test_unexpected_id);
    RUN_TEST(test_silent_camera_is_nack);
    RUN_TEST(test_bus_errors_are_propagated);
    RUN_TEST(test_invalid_arguments);
    return UNITY_END();
}
