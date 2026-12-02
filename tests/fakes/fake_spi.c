#include "fake_spi.h"

#include <string.h>

#include "unity.h"

static bus_status_t fake_transaction(void *ctx, const spi_seg_t *segs, size_t nseg)
{
    fake_spi_t *fake = ctx;
    TEST_ASSERT_TRUE_MESSAGE(fake->count < FAKE_SPI_JOURNAL, "SPI journal overflow");
    TEST_ASSERT_TRUE_MESSAGE(nseg > 0U && nseg <= FAKE_SPI_MAX_SEGS, "bad segment count");

    size_t index = fake->count++;
    fake_spi_txn_t *t = &fake->journal[index];
    memset(t, 0, sizeof *t);
    t->nseg = nseg;
    t->status = index == fake->fail_index ? fake->fail_status : BUS_OK;

    for (size_t s = 0; s < nseg; s++) {
        t->seg_len[s] = segs[s].len;
        t->seg_reads[s] = segs[s].rx != NULL;
        for (size_t i = 0; i < segs[s].len; i++) {
            TEST_ASSERT_TRUE_MESSAGE(t->len < FAKE_SPI_DATA, "SPI frame too long");
            uint8_t in = fake->rx_pos < fake->rx_len ? fake->rx[fake->rx_pos] : 0xFF;
            t->mosi[t->len] = segs[s].tx != NULL ? segs[s].tx[i] : 0xFF;
            if (segs[s].rx != NULL) {
                if (fake->rx_pos < fake->rx_len) {
                    fake->rx_pos++;
                }
                if (t->status == BUS_OK) {
                    segs[s].rx[i] = in;
                }
                t->miso[t->len] = in;
            }
            t->len++;
        }
    }
    return t->status;
}

void fake_spi_init(fake_spi_t *fake)
{
    memset(fake, 0, sizeof *fake);
    fake->dev.ctx = fake;
    fake->dev.transaction = fake_transaction;
    fake->fail_index = SIZE_MAX;
}

void fake_spi_reply(fake_spi_t *fake, const uint8_t *data, size_t len)
{
    TEST_ASSERT_TRUE_MESSAGE(len <= FAKE_SPI_DATA, "SPI reply too long");
    memcpy(fake->rx, data, len);
    fake->rx_len = len;
    fake->rx_pos = 0;
}

void fake_spi_fail_at(fake_spi_t *fake, size_t transaction, bus_status_t status)
{
    fake->fail_index = transaction;
    fake->fail_status = status;
}
