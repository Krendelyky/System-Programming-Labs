#include "fake_clock.h"
#include "fake_spi.h"
#include "mock_spi.h"
#include "unity.h"
#include "w25q.h"

static const uint8_t wren[] = { 0x06 };
static const uint8_t read_status[] = { 0x05 };
static const uint8_t ready[] = { 0x00 };
static const uint8_t busy[] = { 0x01 };
static const uint8_t write_enabled[] = { 0x02 };

static fake_spi_t spi;
static fake_clock_t clk;
static w25q_t dev;

void setUp(void)
{
    fake_spi_init(&spi);
    fake_clock_init(&clk);
}

void tearDown(void) {}

/* A device bound to the strict mock, as if init had succeeded. */
static void use_mock(void)
{
    dev = (w25q_t){ .spi = mock_spi_init(), .clk = &clk.clock };
}

static void expect_status(const uint8_t *status)
{
    mock_spi_expect_query(read_status, 1, status, 1);
}

/* 9F and the three ID bytes must share one CS frame (contract: transaction). */
static void test_init_reads_jedec_id_in_one_frame(void)
{
    static const uint8_t id[] = { 0xEF, 0x40, 0x16 };
    fake_spi_reply(&spi, id, sizeof id);

    TEST_ASSERT_EQUAL(BUS_OK, w25q_init(&dev, &spi.dev, &clk.clock));
    TEST_ASSERT_EQUAL(1, spi.count);
    TEST_ASSERT_EQUAL(2, spi.journal[0].nseg);
    TEST_ASSERT_EQUAL(1, spi.journal[0].seg_len[0]);
    TEST_ASSERT_EQUAL(3, spi.journal[0].seg_len[1]);
    TEST_ASSERT_TRUE(spi.journal[0].seg_reads[1]);
    static const uint8_t mosi[] = { 0x9F, 0xFF, 0xFF, 0xFF };
    TEST_ASSERT_EQUAL_HEX8_ARRAY(mosi, spi.journal[0].mosi, 4);
    TEST_ASSERT_EQUAL_HEX8(0xEF, dev.id.manufacturer);
    TEST_ASSERT_EQUAL_HEX8(0x40, dev.id.memory_type);
    TEST_ASSERT_EQUAL_HEX8(0x16, dev.id.capacity);
}

static void test_read_id_without_init(void)
{
    static const uint8_t id[] = { 0xEF, 0x40, 0x16 };
    fake_spi_reply(&spi, id, sizeof id);
    w25q_t bound = { .spi = &spi.dev };
    w25q_id_t got = { 0 };
    TEST_ASSERT_EQUAL(BUS_OK, w25q_read_id(&bound, &got));
    TEST_ASSERT_EQUAL_HEX8(0x16, got.capacity);
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_read_id(&bound, NULL));
}

static void test_unexpected_id(void)
{
    static const uint8_t ids[][3] = {
        { 0xC2, 0x40, 0x16 }, /* other manufacturer */
        { 0xEF, 0x70, 0x16 }, /* W25Q32JV-IM: not what the stand carries */
        { 0xEF, 0x40, 0x17 }, /* W25Q64 */
        { 0x00, 0x00, 0x00 }, /* MISO stuck low */
        { 0xFF, 0xFF, 0xFF }, /* no device */
    };
    for (size_t i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        setUp();
        fake_spi_reply(&spi, ids[i], 3);
        TEST_ASSERT_EQUAL(BUS_ERR_ID, w25q_init(&dev, &spi.dev, &clk.clock));
        TEST_ASSERT_EQUAL_HEX8(ids[i][0], dev.id.manufacturer);
    }
}

static void test_failed_transaction_is_reported(void)
{
    fake_spi_fail_at(&spi, 0, BUS_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, w25q_init(&dev, &spi.dev, &clk.clock));
    TEST_ASSERT_EQUAL(1, spi.count);
}

static void test_read_sends_24_bit_address(void)
{
    use_mock();
    static const uint8_t cmd[] = { 0x03, 0x12, 0x34, 0x56 };
    static const uint8_t reply[] = { 0xDE, 0xAD };
    mock_spi_expect_query(cmd, sizeof cmd, reply, sizeof reply);

    uint8_t data[2] = { 0 };
    TEST_ASSERT_EQUAL(BUS_OK, w25q_read(&dev, 0x123456, data, sizeof data));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(reply, data, 2);
    mock_spi_verify();
}

/* LR2 task 4.6: WREN -> PAGE PROGRAM -> READ STATUS, each its own frame. */
static void test_write_enable_precedes_page_program(void)
{
    use_mock();
    static const uint8_t cmd[] = { 0x02, 0x00, 0x10, 0x00 };
    static const uint8_t data[] = { 1, 2, 3, 4 };

    expect_status(ready);
    mock_spi_expect_command(wren, 1);
    expect_status(write_enabled);
    mock_spi_expect_write_data(cmd, sizeof cmd, data, sizeof data);
    expect_status(busy);
    expect_status(ready);

    TEST_ASSERT_EQUAL(BUS_OK, w25q_page_program(&dev, 0x1000, data, sizeof data));
    mock_spi_verify();
    TEST_ASSERT_EQUAL_UINT32(1, clk.total_ms);
}

static void test_write_enable_precedes_sector_erase(void)
{
    use_mock();
    static const uint8_t cmd[] = { 0x20, 0x00, 0x20, 0x00 };

    expect_status(ready);
    mock_spi_expect_command(wren, 1);
    expect_status(write_enabled);
    mock_spi_expect_command(cmd, sizeof cmd);
    expect_status(ready);

    TEST_ASSERT_EQUAL(BUS_OK, w25q_sector_erase(&dev, 0x2000));
    mock_spi_verify();
}

static void test_no_program_if_write_enable_fails_on_bus(void)
{
    use_mock();
    static const uint8_t data[] = { 0xAA };
    expect_status(ready);
    mock_spi_expect_failed_command(wren, 1, BUS_ERR_TIMEOUT);

    TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, w25q_page_program(&dev, 0, data, 1));
    mock_spi_verify(); /* the mock rejects any further frame */
}

static void test_no_program_if_write_enable_latch_stays_clear(void)
{
    use_mock();
    static const uint8_t data[] = { 0xAA };
    expect_status(ready);
    mock_spi_expect_command(wren, 1);
    expect_status(ready); /* WEL not set */

    TEST_ASSERT_EQUAL(BUS_ERR_IO, w25q_page_program(&dev, 0, data, 1));
    mock_spi_verify();
}

static void test_stuck_busy_flag_times_out(void)
{
    static uint8_t always_busy[32];
    for (size_t i = 0; i < sizeof always_busy; i++) {
        always_busy[i] = 0x01;
    }
    /* Ready, WEL set, then busy for longer than the program timeout. */
    always_busy[0] = 0x00;
    always_busy[1] = 0x02;
    fake_spi_reply(&spi, always_busy, sizeof always_busy);
    dev = (w25q_t){ .spi = &spi.dev, .clk = &clk.clock };

    static const uint8_t data[] = { 0xAA };
    TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, w25q_page_program(&dev, 0, data, 1));
    TEST_ASSERT_EQUAL_UINT32(10, clk.total_ms);
}

static void test_erase_propagates_every_bus_error(void)
{
    /* status, WREN, status, erase */
    static const uint8_t replies[] = { 0x00, 0x02, 0x00 };
    for (size_t txn = 0; txn < 4; txn++) {
        setUp();
        fake_spi_reply(&spi, replies, sizeof replies);
        fake_spi_fail_at(&spi, txn, BUS_ERR_IO);
        dev = (w25q_t){ .spi = &spi.dev, .clk = &clk.clock };

        TEST_ASSERT_EQUAL(BUS_ERR_IO, w25q_sector_erase(&dev, 0));
        TEST_ASSERT_EQUAL(txn + 1, spi.count);
    }
}

/* Data written through the driver comes back byte for byte (LR2 task 4.2). */
static void test_program_then_read_round_trip(void)
{
    use_mock();
    static const uint8_t pattern[] = { 0xA5, 0x5A, 0x00, 0xFF };
    static const uint8_t prog[] = { 0x02, 0x00, 0x00, 0x00 };
    static const uint8_t rd[] = { 0x03, 0x00, 0x00, 0x00 };
    expect_status(ready);
    mock_spi_expect_command(wren, 1);
    expect_status(write_enabled);
    mock_spi_expect_write_data(prog, sizeof prog, pattern, sizeof pattern);
    expect_status(ready);
    mock_spi_expect_query(rd, sizeof rd, pattern, sizeof pattern);

    uint8_t back[sizeof pattern] = { 0 };
    TEST_ASSERT_EQUAL(BUS_OK, w25q_page_program(&dev, 0, pattern, sizeof pattern));
    TEST_ASSERT_EQUAL(BUS_OK, w25q_read(&dev, 0, back, sizeof back));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(pattern, back, sizeof pattern);
    mock_spi_verify();
}

static void test_rejects_bad_arguments_without_touching_the_bus(void)
{
    use_mock();
    uint8_t data[8] = { 0 };

    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_page_program(&dev, 0x00FC, data, 5));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_page_program(&dev, 0, data, 0));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_page_program(&dev, W25Q32_SIZE, data, 1));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_sector_erase(&dev, 0x0100));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_sector_erase(&dev, W25Q32_SIZE));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_read(&dev, W25Q32_SIZE - 4, data, 5));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_read(&dev, 0, NULL, 1));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_init(&dev, NULL, &clk.clock));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_init(&dev, &spi.dev, NULL));
    mock_spi_verify();
}

/* Start only: one status read, WREN with its check, the command, no waiting. */
static void test_start_erase_does_not_wait(void)
{
    w25q_t flash = { .spi = &spi.dev, .clk = &clk.clock };
    static const uint8_t replies[] = { 0x00, 0x02 }; /* ready, then WEL set */
    fake_spi_init(&spi);
    fake_spi_reply(&spi, replies, sizeof replies);
    TEST_ASSERT_EQUAL(BUS_OK, w25q_start_sector_erase(&flash, 0x1000));
    TEST_ASSERT_EQUAL(4, spi.count);
    TEST_ASSERT_EQUAL_HEX8(0x06, spi.journal[1].mosi[0]);
    TEST_ASSERT_EQUAL_HEX8(0x20, spi.journal[3].mosi[0]);
    TEST_ASSERT_EQUAL_UINT32(0, clk.total_ms);
}

static void test_start_while_busy_sends_nothing_else(void)
{
    w25q_t flash = { .spi = &spi.dev, .clk = &clk.clock };
    static const uint8_t busy_status[] = { 0x01, 0x01, 0x01 };
    static const uint8_t data[] = { 0x55 };
    fake_spi_init(&spi);
    fake_spi_reply(&spi, busy_status, sizeof busy_status);
    TEST_ASSERT_EQUAL(BUS_ERR_BUSY, w25q_start_page_program(&flash, 0, data, 1));
    TEST_ASSERT_EQUAL(BUS_ERR_BUSY, w25q_start_sector_erase(&flash, 0));
    bool busy = false;
    TEST_ASSERT_EQUAL(BUS_OK, w25q_busy(&flash, &busy));
    TEST_ASSERT_TRUE(busy);
    TEST_ASSERT_EQUAL(3, spi.count);
}

static void test_start_rejects_bad_arguments_and_reports_bus_errors(void)
{
    w25q_t flash = { .spi = &spi.dev, .clk = &clk.clock };
    static const uint8_t data[] = { 0x55 };
    fake_spi_init(&spi);
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_start_sector_erase(&flash, 1));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_start_page_program(&flash, 0, data, 0));
    TEST_ASSERT_EQUAL(BUS_ERR_PARAM, w25q_busy(&flash, NULL));
    TEST_ASSERT_EQUAL(0, spi.count);
    fake_spi_fail_at(&spi, 0, BUS_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, w25q_start_page_program(&flash, 0, data, 1));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_reads_jedec_id_in_one_frame);
    RUN_TEST(test_read_id_without_init);
    RUN_TEST(test_unexpected_id);
    RUN_TEST(test_failed_transaction_is_reported);
    RUN_TEST(test_read_sends_24_bit_address);
    RUN_TEST(test_write_enable_precedes_page_program);
    RUN_TEST(test_write_enable_precedes_sector_erase);
    RUN_TEST(test_no_program_if_write_enable_fails_on_bus);
    RUN_TEST(test_no_program_if_write_enable_latch_stays_clear);
    RUN_TEST(test_stuck_busy_flag_times_out);
    RUN_TEST(test_erase_propagates_every_bus_error);
    RUN_TEST(test_program_then_read_round_trip);
    RUN_TEST(test_rejects_bad_arguments_without_touching_the_bus);
    RUN_TEST(test_start_erase_does_not_wait);
    RUN_TEST(test_start_while_busy_sends_nothing_else);
    RUN_TEST(test_start_rejects_bad_arguments_and_reports_bus_errors);
    return UNITY_END();
}
