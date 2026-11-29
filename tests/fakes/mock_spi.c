#include "mock_spi.h"

#include <string.h>

#include "unity.h"

#define MAX_EXPECTATIONS 32
#define MAX_BYTES        32

typedef struct {
    size_t cmd_len;
    uint8_t cmd[MAX_BYTES];
    int data_read;            /* second segment: 0 none, 1 write, 2 read */
    size_t data_len;
    uint8_t data[MAX_BYTES];  /* bytes expected (write) or returned (read) */
    bus_status_t status;
} expectation_t;

static expectation_t queue[MAX_EXPECTATIONS];
static size_t queued, consumed;
static spi_dev_t dev;

static void push(const uint8_t *cmd, size_t cmd_len, int data_kind, const uint8_t *data,
                 size_t data_len, bus_status_t status)
{
    TEST_ASSERT_TRUE_MESSAGE(queued < MAX_EXPECTATIONS, "too many expectations");
    TEST_ASSERT_TRUE_MESSAGE(cmd_len <= MAX_BYTES && data_len <= MAX_BYTES,
                             "expectation too long");
    expectation_t *e = &queue[queued++];
    memset(e, 0, sizeof *e);
    memcpy(e->cmd, cmd, cmd_len);
    e->cmd_len = cmd_len;
    e->data_read = data_kind;
    if (data_len > 0U) {
        memcpy(e->data, data, data_len);
    }
    e->data_len = data_len;
    e->status = status;
}

static bus_status_t on_transaction(void *ctx, const spi_seg_t *segs, size_t nseg)
{
    (void)ctx;
    TEST_ASSERT_TRUE_MESSAGE(consumed < queued, "unexpected SPI transaction");
    const expectation_t *e = &queue[consumed++];

    TEST_ASSERT_EQUAL_MESSAGE(e->data_read == 0 ? 1 : 2, nseg, "SPI segment count");
    TEST_ASSERT_NOT_NULL_MESSAGE(segs[0].tx, "command segment has no tx");
    TEST_ASSERT_NULL_MESSAGE(segs[0].rx, "command segment reads");
    TEST_ASSERT_EQUAL_MESSAGE(e->cmd_len, segs[0].len, "SPI command length");
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(e->cmd, segs[0].tx, e->cmd_len, "SPI command bytes");

    if (e->data_read == 1) {
        TEST_ASSERT_NOT_NULL_MESSAGE(segs[1].tx, "write segment has no tx");
        TEST_ASSERT_NULL_MESSAGE(segs[1].rx, "write segment reads");
        TEST_ASSERT_EQUAL_MESSAGE(e->data_len, segs[1].len, "SPI write length");
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(e->data, segs[1].tx, e->data_len,
                                             "SPI write bytes");
    } else if (e->data_read == 2) {
        TEST_ASSERT_NULL_MESSAGE(segs[1].tx, "read segment sends data");
        TEST_ASSERT_NOT_NULL_MESSAGE(segs[1].rx, "read segment has no rx");
        TEST_ASSERT_EQUAL_MESSAGE(e->data_len, segs[1].len, "SPI read length");
        if (e->status == BUS_OK) {
            memcpy(segs[1].rx, e->data, e->data_len);
        }
    }
    return e->status;
}

const spi_dev_t *mock_spi_init(void)
{
    queued = 0;
    consumed = 0;
    dev = (spi_dev_t){ .transaction = on_transaction, .ctx = NULL };
    return &dev;
}

void mock_spi_expect_command(const uint8_t *tx, size_t tx_len)
{
    push(tx, tx_len, 0, NULL, 0, BUS_OK);
}

void mock_spi_expect_failed_command(const uint8_t *tx, size_t tx_len, bus_status_t status)
{
    push(tx, tx_len, 0, NULL, 0, status);
}

void mock_spi_expect_write_data(const uint8_t *cmd, size_t cmd_len, const uint8_t *data,
                                size_t len)
{
    push(cmd, cmd_len, 1, data, len, BUS_OK);
}

void mock_spi_expect_query(const uint8_t *cmd, size_t cmd_len, const uint8_t *reply,
                           size_t reply_len)
{
    push(cmd, cmd_len, 2, reply, reply_len, BUS_OK);
}

void mock_spi_verify(void)
{
    TEST_ASSERT_EQUAL_MESSAGE(queued, consumed, "expected SPI transactions did not happen");
}
