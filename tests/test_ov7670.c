#include "board.h"
#include "fake_board.h"
#include "fake_clock.h"
#include "fake_i2c.h"
#include "ov7670.h"
#include "unity.h"

static fake_i2c_t i2c;
static fake_i2c_device_t *chip;
static ov7670_t dev;

void setUp(void)
{
    fake_i2c_init(&i2c);
    chip = fake_i2c_add(&i2c, BOARD_ADDR_OV7670);
    chip->regs[0x0A] = 0x76;
    chip->regs[0x0B] = 0x73;
}

void tearDown(void) {}

static bus_status_t init(void)
{
    return ov7670_init(&dev, &i2c.bus, BOARD_ADDR_OV7670);
}

/* SCCB: no repeated START, so write_read must never be used. */
static void test_identification_uses_two_phase_reads(void)
{
    TEST_ASSERT_EQUAL(BUS_OK, init());
    TEST_ASSERT_EQUAL_HEX8(0x76, dev.pid);
    TEST_ASSERT_EQUAL_HEX8(0x73, dev.ver);

    TEST_ASSERT_EQUAL(4, i2c.count);
    for (size_t i = 0; i < 4; i += 2) {
        TEST_ASSERT_EQUAL(I2C_OP_WRITE, i2c.journal[i].op);
        TEST_ASSERT_EQUAL(1, i2c.journal[i].len);
        TEST_ASSERT_EQUAL(I2C_OP_READ, i2c.journal[i + 1].op);
        TEST_ASSERT_EQUAL(1, i2c.journal[i + 1].len);
    }
    TEST_ASSERT_EQUAL_HEX8(0x0A, i2c.journal[0].data[0]);
    TEST_ASSERT_EQUAL_HEX8(0x0B, i2c.journal[2].data[0]);
}

static void test_read_id_without_init(void)
{
    ov7670_t bound = { .bus = &i2c.bus, .addr = BOARD_ADDR_OV7670 };
    uint8_t pid = 0, ver = 0;
    TEST_ASSERT_EQUAL(BUS_OK, ov7670_read_id(&bound, &pid, &ver));
    TEST_ASSERT_EQUAL_HEX8(0x76, pid);
    TEST_ASSERT_EQUAL_HEX8(0x73, ver);
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, ov7670_read_id(&bound, NULL, &ver));
}

static void test_unexpected_pid(void)
{
    chip->regs[0x0A] = 0x26; /* OV2640 */
    TEST_ASSERT_EQUAL(BUS_ERR_ID, init());
    TEST_ASSERT_EQUAL_HEX8(0x26, dev.pid);
}

static void test_unexpected_ver(void)
{
    chip->regs[0x0B] = 0x70;
    TEST_ASSERT_EQUAL(BUS_ERR_ID, init());
    TEST_ASSERT_EQUAL_HEX8(0x70, dev.ver);
}

static void test_silent_camera_is_nack(void)
{
    chip->addr = 0x30; /* e.g. XCLK not running */
    TEST_ASSERT_EQUAL(BUS_ERR_NACK, init());
    TEST_ASSERT_EQUAL(1, i2c.count);
}

static void test_bus_errors_are_propagated(void)
{
    for (size_t step = 0; step < 4; step++) {
        setUp();
        fake_i2c_fail_at(&i2c, step, BUS_ERR_TIMEOUT);
        TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, init());
        TEST_ASSERT_EQUAL(step + 1, i2c.count);
    }
}

/* Same sequence as the LR2 bring-up firmware: PWDN low, RESET pulse, wait. */
static void test_hard_reset_sequence(void)
{
    fake_clock_t clk;
    fake_gpio_t reset, pwdn;
    fake_clock_init(&clk);
    fake_gpio_init(&reset, 1, &clk);
    fake_gpio_init(&pwdn, 1, &clk);

    TEST_ASSERT_EQUAL(BUS_OK, ov7670_hard_reset(&reset.line, &pwdn.line, &clk.clock));

    TEST_ASSERT_EQUAL(1, pwdn.writes);
    TEST_ASSERT_EQUAL(0, pwdn.log[0]);
    TEST_ASSERT_EQUAL(2, reset.writes);
    TEST_ASSERT_EQUAL(0, reset.log[0]);
    TEST_ASSERT_EQUAL(1, reset.log[1]);
    TEST_ASSERT_EQUAL_UINT32(0, reset.log_ms[0]);
    TEST_ASSERT_EQUAL_UINT32(OV7670_RESET_LOW_MS, reset.log_ms[1]);
    TEST_ASSERT_EQUAL_UINT32(OV7670_RESET_LOW_MS + OV7670_RESET_WAIT_MS, clk.now_ms);
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, ov7670_hard_reset(NULL, &pwdn.line, &clk.clock));
}

static void test_invalid_arguments(void)
{
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, ov7670_init(NULL, &i2c.bus, BOARD_ADDR_OV7670));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, ov7670_read_reg(&dev, 0x0A, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_identification_uses_two_phase_reads);
    RUN_TEST(test_read_id_without_init);
    RUN_TEST(test_unexpected_pid);
    RUN_TEST(test_unexpected_ver);
    RUN_TEST(test_silent_camera_is_nack);
    RUN_TEST(test_bus_errors_are_propagated);
    RUN_TEST(test_hard_reset_sequence);
    RUN_TEST(test_invalid_arguments);
    return UNITY_END();
}
