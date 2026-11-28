#include "fake_delay.h"
#include "fake_spi.h"
#include "mock_spi.h"
#include "unity.h"
#include "w25qxx.h"

static const uint8_t wren[] = { 0x06 };
static const uint8_t read_status[] = { 0x05 };
static const uint8_t ready[] = { 0x00 };
static const uint8_t busy[] = { 0x01 };
static const uint8_t write_enabled[] = { 0x02 };

static fake_spi_t spi;
static fake_delay_t delay;
static w25qxx_t dev;

void setUp(void)
{
    fake_spi_init(&spi);
    fake_delay_init(&delay);
}

void tearDown(void) {}

/* A device bound to the strict mock, as if init had succeeded. */
static void use_mock(void)
{
    dev = (w25qxx_t){ .spi = mock_spi_init(), .delay = &delay.delay };
}

static void expect_status(const uint8_t *status)
{
    mock_spi_expect_query(read_status, 1, status, 1);
}

static void test_init_reads_jedec_id_in_one_frame(void)
{
    static const uint8_t id[] = { 0xEF, 0x40, 0x16 };
    fake_spi_reply(&spi, id, sizeof id);

    TEST_ASSERT_EQUAL(DEV_OK, w25qxx_init(&dev, &spi.bus, &delay.delay));
    TEST_ASSERT_EQUAL(4, spi.count);
    TEST_ASSERT_EQUAL(SPI_OP_SELECT, spi.journal[0].op);
    TEST_ASSERT_EQUAL_HEX8(0x9F, spi.journal[1].data[0]);
    TEST_ASSERT_EQUAL(3, spi.journal[2].len);
    TEST_ASSERT_EQUAL(SPI_OP_DESELECT, spi.journal[3].op);
    TEST_ASSERT_EQUAL_HEX8(0x16, dev.id.capacity);
}

static void test_init_accepts_jv_im_variant(void)
{
    static const uint8_t id[] = { 0xEF, 0x70, 0x16 };
    fake_spi_reply(&spi, id, sizeof id);
    TEST_ASSERT_EQUAL(DEV_OK, w25qxx_init(&dev, &spi.bus, &delay.delay));
}

static void test_unexpected_id(void)
{
    static const uint8_t ids[][3] = {
        { 0xC2, 0x40, 0x16 }, /* other manufacturer */
        { 0xEF, 0x60, 0x16 }, /* other memory type */
        { 0xEF, 0x40, 0x17 }, /* W25Q64 */
        { 0x00, 0x00, 0x00 }, /* MISO stuck low */
        { 0xFF, 0xFF, 0xFF }, /* no device */
    };
    for (size_t i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        setUp();
        fake_spi_reply(&spi, ids[i], 3);
        TEST_ASSERT_EQUAL(DEV_ERR_ID, w25qxx_init(&dev, &spi.bus, &delay.delay));
        TEST_ASSERT_EQUAL_HEX8(ids[i][0], dev.id.manufacturer);
    }
}

static void test_timeout_still_releases_chip_select(void)
{
    for (size_t transfer = 0; transfer < 2; transfer++) {
        setUp();
        fake_spi_fail_at(&spi, transfer, DEV_ERR_TIMEOUT);
        TEST_ASSERT_EQUAL(DEV_ERR_TIMEOUT, w25qxx_init(&dev, &spi.bus, &delay.delay));
        TEST_ASSERT_EQUAL(SPI_OP_DESELECT, spi.journal[spi.count - 1].op);
    }
}

static void test_read_sends_24_bit_address(void)
{
    use_mock();
    static const uint8_t cmd[] = { 0x03, 0x12, 0x34, 0x56 };
    static const uint8_t reply[] = { 0xDE, 0xAD };
    mock_spi_expect_query(cmd, sizeof cmd, reply, sizeof reply);

    uint8_t data[2] = { 0 };
    TEST_ASSERT_EQUAL(DEV_OK, w25qxx_read(&dev, 0x123456, data, sizeof data));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(reply, data, 2);
    mock_spi_verify();
}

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

    TEST_ASSERT_EQUAL(DEV_OK, w25qxx_page_program(&dev, 0x1000, data, sizeof data));
    mock_spi_verify();
    TEST_ASSERT_EQUAL_UINT32(1, delay.total_ms);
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

    TEST_ASSERT_EQUAL(DEV_OK, w25qxx_sector_erase(&dev, 0x2000));
    mock_spi_verify();
}

static void test_no_program_if_write_enable_fails_on_bus(void)
{
    use_mock();
    static const uint8_t data[] = { 0xAA };
    expect_status(ready);
    mock_spi_expect_failed_command(wren, 1, DEV_ERR_TIMEOUT);

    TEST_ASSERT_EQUAL(DEV_ERR_TIMEOUT, w25qxx_page_program(&dev, 0, data, 1));
    mock_spi_verify(); /* the mock rejects any further frame */
}

static void test_no_program_if_write_enable_latch_stays_clear(void)
{
    use_mock();
    static const uint8_t data[] = { 0xAA };
    expect_status(ready);
    mock_spi_expect_command(wren, 1);
    expect_status(ready); /* WEL not set */

    TEST_ASSERT_EQUAL(DEV_ERR_IO, w25qxx_page_program(&dev, 0, data, 1));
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
    dev = (w25qxx_t){ .spi = &spi.bus, .delay = &delay.delay };

    static const uint8_t data[] = { 0xAA };
    TEST_ASSERT_EQUAL(DEV_ERR_TIMEOUT, w25qxx_page_program(&dev, 0, data, 1));
    TEST_ASSERT_EQUAL_UINT32(10, delay.total_ms);
}

static void test_erase_propagates_every_bus_error(void)
{
    /* status, status data, WREN, status, status data, erase */
    static const uint8_t replies[] = { 0x00, 0x02, 0x00 };
    for (size_t transfer = 0; transfer < 6; transfer++) {
        setUp();
        fake_spi_reply(&spi, replies, sizeof replies);
        fake_spi_fail_at(&spi, transfer, DEV_ERR_IO);
        dev = (w25qxx_t){ .spi = &spi.bus, .delay = &delay.delay };

        TEST_ASSERT_EQUAL(DEV_ERR_IO, w25qxx_sector_erase(&dev, 0));
        TEST_ASSERT_EQUAL(transfer + 1, spi.transfers);
    }
}

static void test_rejects_bad_arguments_without_touching_the_bus(void)
{
    use_mock();
    uint8_t data[8] = { 0 };

    TEST_ASSERT_EQUAL(DEV_ERR_ARG, w25qxx_page_program(&dev, 0x00FC, data, 5));
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, w25qxx_page_program(&dev, 0, data, 0));
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, w25qxx_page_program(&dev, W25Q32_SIZE, data, 1));
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, w25qxx_sector_erase(&dev, 0x0100));
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, w25qxx_sector_erase(&dev, W25Q32_SIZE));
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, w25qxx_read(&dev, W25Q32_SIZE - 4, data, 5));
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, w25qxx_read(&dev, 0, NULL, 1));
    TEST_ASSERT_EQUAL(DEV_ERR_ARG, w25qxx_init(&dev, NULL, &delay.delay));
    mock_spi_verify();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_reads_jedec_id_in_one_frame);
    RUN_TEST(test_init_accepts_jv_im_variant);
    RUN_TEST(test_unexpected_id);
    RUN_TEST(test_timeout_still_releases_chip_select);
    RUN_TEST(test_read_sends_24_bit_address);
    RUN_TEST(test_write_enable_precedes_page_program);
    RUN_TEST(test_write_enable_precedes_sector_erase);
    RUN_TEST(test_no_program_if_write_enable_fails_on_bus);
    RUN_TEST(test_no_program_if_write_enable_latch_stays_clear);
    RUN_TEST(test_stuck_busy_flag_times_out);
    RUN_TEST(test_erase_propagates_every_bus_error);
    RUN_TEST(test_rejects_bad_arguments_without_touching_the_bus);
    return UNITY_END();
}
