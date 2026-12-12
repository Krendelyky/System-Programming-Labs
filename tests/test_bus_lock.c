/*
 * A shared bus (Platform/bus_lock.c, LR4): every transaction goes through the
 * mutex, and a bus another task holds answers BUS_ERR_BUSY without touching
 * the hardware.
 */
#include "bus_lock.h"
#include "fake_board.h"
#include "fake_os.h"
#include "unity.h"

static unsigned calls;
static os_mutex_t held_during; /* the lock the inner bus saw taken, if any */
static bus_lock_i2c_t i2c_ctx;
static bus_lock_spi_t spi_ctx;

static void note_call(void)
{
    calls++;
    held_during = i2c_ctx.lock->taken ? i2c_ctx.lock : spi_ctx.lock->taken ? spi_ctx.lock : NULL;
}

static bus_status_t inner_write(void *ctx, uint8_t addr7, const uint8_t *tx, size_t n)
{
    (void)ctx;
    (void)addr7;
    (void)tx;
    (void)n;
    note_call();
    return BUS_ERR_NACK;
}

static bus_status_t inner_read(void *ctx, uint8_t addr7, uint8_t *rx, size_t n)
{
    (void)ctx;
    (void)addr7;
    (void)rx;
    (void)n;
    note_call();
    return BUS_OK;
}

static bus_status_t inner_write_read(void *ctx, uint8_t addr7, const uint8_t *tx, size_t ntx,
                                     uint8_t *rx, size_t nrx)
{
    (void)ctx;
    (void)addr7;
    (void)tx;
    (void)ntx;
    (void)rx;
    (void)nrx;
    note_call();
    return BUS_ERR_TIMEOUT;
}

static bus_status_t inner_transaction(void *ctx, const spi_seg_t *segs, size_t nseg)
{
    (void)ctx;
    (void)segs;
    (void)nseg;
    note_call();
    return BUS_OK;
}

static const i2c_bus_t inner_i2c = { inner_write, inner_read, inner_write_read, NULL };
static const spi_dev_t inner_spi = { inner_transaction, NULL };
static i2c_bus_t i2c;
static spi_dev_t spi;

void setUp(void)
{
    fake_board_reset();
    calls = 0;
    held_during = NULL;
    i2c_ctx = (bus_lock_i2c_t){ .inner = &inner_i2c, .lock = os_mutex_create(), .timeout_ms = 100 };
    spi_ctx = (bus_lock_spi_t){ .inner = &inner_spi, .lock = os_mutex_create(), .timeout_ms = 100 };
    bus_lock_i2c_bind(&i2c, &i2c_ctx);
    bus_lock_spi_bind(&spi, &spi_ctx);
}

void tearDown(void) {}

static void test_i2c_calls_pass_through_under_the_lock(void)
{
    uint8_t b = 0;
    TEST_ASSERT_EQUAL(BUS_ERR_NACK, i2c.write(i2c.ctx, 0x1D, &b, 1));
    TEST_ASSERT_EQUAL_PTR(i2c_ctx.lock, held_during);
    TEST_ASSERT_EQUAL(BUS_OK, i2c.read(i2c.ctx, 0x1D, &b, 1));
    TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, i2c_read_regs(&i2c, 0x1D, 0x0F, &b, 1));
    TEST_ASSERT_EQUAL(3, calls);
    TEST_ASSERT_FALSE(i2c_ctx.lock->taken); /* given back after every call */
    TEST_ASSERT_EQUAL(3, i2c_ctx.lock->takes);
}

static void test_held_i2c_bus_is_busy(void)
{
    TEST_ASSERT_TRUE(os_mutex_take(i2c_ctx.lock, 0)); /* another task holds it */
    uint8_t b = 0;
    TEST_ASSERT_EQUAL(BUS_ERR_BUSY, i2c.write(i2c.ctx, 0x1D, &b, 1));
    TEST_ASSERT_EQUAL(BUS_ERR_BUSY, i2c.read(i2c.ctx, 0x1D, &b, 1));
    TEST_ASSERT_EQUAL(BUS_ERR_BUSY, i2c_read_regs(&i2c, 0x1D, 0x0F, &b, 1));
    TEST_ASSERT_EQUAL(0, calls);
}

static void test_spi_transaction_under_the_lock(void)
{
    const uint8_t cmd = 0x9F;
    const spi_seg_t seg = { .tx = &cmd, .rx = NULL, .len = 1 };
    TEST_ASSERT_EQUAL(BUS_OK, spi.transaction(spi.ctx, &seg, 1));
    TEST_ASSERT_EQUAL(1, calls);
    TEST_ASSERT_FALSE(spi_ctx.lock->taken);
    TEST_ASSERT_TRUE(os_mutex_take(spi_ctx.lock, 0));
    TEST_ASSERT_EQUAL(BUS_ERR_BUSY, spi.transaction(spi.ctx, &seg, 1));
    TEST_ASSERT_EQUAL(1, calls);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_i2c_calls_pass_through_under_the_lock);
    RUN_TEST(test_held_i2c_bus_is_busy);
    RUN_TEST(test_spi_transaction_under_the_lock);
    return UNITY_END();
}
