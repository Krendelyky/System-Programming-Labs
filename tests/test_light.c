#include "board.h"
#include "fake_i2c.h"
#include "light.h"
#include "unity.h"

static fake_i2c_t i2c;
static fake_i2c_device_t *chip;
static light_sensor_t l;

void setUp(void)
{
    fake_i2c_init(&i2c);
    chip = fake_i2c_add(&i2c, BOARD_ADDR_OV7670);
    light_sensor_init(&l, &i2c.bus, BOARD_ADDR_OV7670);
}

void tearDown(void) {}

/* Dark room on the stand: exposure 509 rows, gain 0x0FF (x31). */
static void test_a_read_stores_exposure_times_gain(void)
{
    chip->regs[OV7670_REG_AECHH] = 0x00;
    chip->regs[OV7670_REG_AECH] = 0x7F; /* 509 = 0x1FD: 0x7F << 2 | 01 */
    chip->regs[OV7670_REG_COM1] = 0x01;
    chip->regs[OV7670_REG_VREF] = 0x00;
    chip->regs[OV7670_REG_GAIN] = 0xFF;
    TEST_ASSERT_TRUE(light_sensor_read(&l));
    TEST_ASSERT_EQUAL_UINT32(509U * 496U, l.darkness);
    TEST_ASSERT_EQUAL_UINT32(1, l.count);
    TEST_ASSERT_EQUAL_UINT32(0, l.errors);
}

static void test_a_failed_read_keeps_the_last_sample(void)
{
    chip->regs[OV7670_REG_AECH] = 0x01;
    TEST_ASSERT_TRUE(light_sensor_read(&l));
    const uint32_t last = l.darkness;
    chip->addr = 0x30; /* camera gone */
    TEST_ASSERT_FALSE(light_sensor_read(&l));
    TEST_ASSERT_EQUAL_UINT32(last, l.darkness);
    TEST_ASSERT_EQUAL_UINT32(1, l.count);
    TEST_ASSERT_EQUAL_UINT32(1, l.errors);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_read_stores_exposure_times_gain);
    RUN_TEST(test_a_failed_read_keeps_the_last_sample);
    return UNITY_END();
}
