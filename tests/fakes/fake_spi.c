#include "fake_spi.h"

#include <string.h>

#include "unity.h"

static fake_spi_entry_t *record(fake_spi_t *fake, fake_spi_op_t op, size_t len)
{
    TEST_ASSERT_TRUE_MESSAGE(fake->count < FAKE_SPI_JOURNAL, "SPI journal overflow");
    TEST_ASSERT_TRUE_MESSAGE(len <= FAKE_SPI_DATA, "SPI transfer too long");
    fake_spi_entry_t *e = &fake->journal[fake->count++];
    e->op = op;
    e->len = len;
    return e;
}

static void fake_select(void *ctx)
{
    (void)record(ctx, SPI_OP_SELECT, 0);
}

static void fake_deselect(void *ctx)
{
    (void)record(ctx, SPI_OP_DESELECT, 0);
}

static dev_status_t fake_write(void *ctx, const uint8_t *data, size_t len)
{
    fake_spi_t *fake = ctx;
    memcpy(record(fake, SPI_OP_WRITE, len)->data, data, len);
    return fake->transfers++ == fake->fail_index ? fake->fail_status : DEV_OK;
}

static dev_status_t fake_read(void *ctx, uint8_t *data, size_t len)
{
    fake_spi_t *fake = ctx;
    fake_spi_entry_t *e = record(fake, SPI_OP_READ, len);
    if (fake->transfers++ == fake->fail_index) {
        return fake->fail_status;
    }
    for (size_t i = 0; i < len; i++) {
        data[i] = fake->rx_pos < fake->rx_len ? fake->rx[fake->rx_pos++] : 0xFF;
        e->data[i] = data[i];
    }
    return DEV_OK;
}

void fake_spi_init(fake_spi_t *fake)
{
    memset(fake, 0, sizeof *fake);
    fake->bus.ctx = fake;
    fake->bus.select = fake_select;
    fake->bus.deselect = fake_deselect;
    fake->bus.write = fake_write;
    fake->bus.read = fake_read;
    fake->fail_index = SIZE_MAX;
}

void fake_spi_reply(fake_spi_t *fake, const uint8_t *data, size_t len)
{
    TEST_ASSERT_TRUE_MESSAGE(len <= FAKE_SPI_DATA, "SPI reply too long");
    memcpy(fake->rx, data, len);
    fake->rx_len = len;
    fake->rx_pos = 0;
}

void fake_spi_fail_at(fake_spi_t *fake, size_t transfer, dev_status_t status)
{
    fake->fail_index = transfer;
    fake->fail_status = status;
}
