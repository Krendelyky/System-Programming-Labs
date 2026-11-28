#include "mock_spi.h"

#include <string.h>

#include "unity.h"

#define MAX_EXPECTATIONS 64
#define MAX_BYTES        32

typedef enum { EXPECT_SELECT, EXPECT_DESELECT, EXPECT_WRITE, EXPECT_READ } kind_t;

typedef struct {
    kind_t kind;
    size_t len;
    uint8_t bytes[MAX_BYTES];
    dev_status_t status;
} expectation_t;

static expectation_t queue[MAX_EXPECTATIONS];
static size_t queued, consumed;
static spi_bus_t bus;

static void push(kind_t kind, const uint8_t *bytes, size_t len, dev_status_t status)
{
    TEST_ASSERT_TRUE_MESSAGE(queued < MAX_EXPECTATIONS, "too many expectations");
    TEST_ASSERT_TRUE_MESSAGE(len <= MAX_BYTES, "expectation too long");
    expectation_t *e = &queue[queued++];
    e->kind = kind;
    e->len = len;
    e->status = status;
    if (len > 0U) {
        memcpy(e->bytes, bytes, len);
    }
}

static const expectation_t *pop(kind_t kind)
{
    TEST_ASSERT_TRUE_MESSAGE(consumed < queued, "unexpected SPI call");
    const expectation_t *e = &queue[consumed++];
    TEST_ASSERT_EQUAL_MESSAGE(e->kind, kind, "SPI calls out of order");
    return e;
}

static void on_select(void *ctx)
{
    (void)ctx;
    (void)pop(EXPECT_SELECT);
}

static void on_deselect(void *ctx)
{
    (void)ctx;
    (void)pop(EXPECT_DESELECT);
}

static dev_status_t on_write(void *ctx, const uint8_t *data, size_t len)
{
    (void)ctx;
    const expectation_t *e = pop(EXPECT_WRITE);
    TEST_ASSERT_EQUAL_MESSAGE(e->len, len, "SPI write length");
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(e->bytes, data, len, "SPI write bytes");
    return e->status;
}

static dev_status_t on_read(void *ctx, uint8_t *data, size_t len)
{
    (void)ctx;
    const expectation_t *e = pop(EXPECT_READ);
    TEST_ASSERT_EQUAL_MESSAGE(e->len, len, "SPI read length");
    if (e->status == DEV_OK) {
        memcpy(data, e->bytes, len);
    }
    return e->status;
}

const spi_bus_t *mock_spi_init(void)
{
    queued = 0;
    consumed = 0;
    bus = (spi_bus_t){ .select = on_select, .deselect = on_deselect,
                       .write = on_write, .read = on_read };
    return &bus;
}

void mock_spi_expect_command(const uint8_t *tx, size_t tx_len)
{
    mock_spi_expect_failed_command(tx, tx_len, DEV_OK);
}

void mock_spi_expect_failed_command(const uint8_t *tx, size_t tx_len, dev_status_t status)
{
    push(EXPECT_SELECT, NULL, 0, DEV_OK);
    push(EXPECT_WRITE, tx, tx_len, status);
    push(EXPECT_DESELECT, NULL, 0, DEV_OK);
}

void mock_spi_expect_write_data(const uint8_t *cmd, size_t cmd_len, const uint8_t *data,
                                size_t len)
{
    push(EXPECT_SELECT, NULL, 0, DEV_OK);
    push(EXPECT_WRITE, cmd, cmd_len, DEV_OK);
    push(EXPECT_WRITE, data, len, DEV_OK);
    push(EXPECT_DESELECT, NULL, 0, DEV_OK);
}

void mock_spi_expect_query(const uint8_t *cmd, size_t cmd_len, const uint8_t *reply,
                           size_t reply_len)
{
    push(EXPECT_SELECT, NULL, 0, DEV_OK);
    push(EXPECT_WRITE, cmd, cmd_len, DEV_OK);
    push(EXPECT_READ, reply, reply_len, DEV_OK);
    push(EXPECT_DESELECT, NULL, 0, DEV_OK);
}

void mock_spi_verify(void)
{
    TEST_ASSERT_EQUAL_MESSAGE(queued, consumed, "expected SPI calls did not happen");
}
