/*
 * LR2 task 4.6: bytes seen on the bus by the logic analyzer must give, after
 * the driver, the same values the firmware printed in the UART log.
 *
 * Each test replays one docs/captures/<name>.txt export as a strict bus (the
 * driver must send the same frames the stand sent) and compares the driver's
 * result with the UART line quoted in the matching .md file.
 */
#include <string.h>

#include "bmp180.h"
#include "board.h"
#include "capture.h"
#include "fake_clock.h"
#include "l3gd20.h"
#include "lsm303d.h"
#include "ov7670.h"
#include "unity.h"
#include "w25q.h"
#include "vec3.h"

static capture_i2c_t i2c;
static capture_spi_t spi;
static fake_clock_t clk;

void setUp(void)
{
    fake_clock_init(&clk);
}

void tearDown(void) {}

/* i2c_all_ids_calib: three WHO_AM_I reads, then the 22 BMP180 calibration bytes.
 * The same frames come from lsm303d_read_id, l3gd20_read_id and bmp180_init. */
static void test_i2c_ids_and_bmp180_calibration(void)
{
    capture_i2c_load(&i2c, "i2c_all_ids_calib.txt");

    lsm303d_t acc = { .bus = &i2c.bus, .addr = BOARD_ADDR_LSM303D };
    l3gd20_t gyro = { .bus = &i2c.bus, .addr = BOARD_ADDR_L3GD20 };
    bmp180_t baro;
    uint8_t id = 0;

    TEST_ASSERT_EQUAL(BUS_OK, lsm303d_read_id(&acc, &id));
    TEST_ASSERT_EQUAL_HEX8(LSM303D_WHO_AM_I, id);
    TEST_ASSERT_EQUAL(BUS_OK, l3gd20_read_id(&gyro, &id));
    TEST_ASSERT_EQUAL_HEX8(L3GD20_WHO_AM_I, id);
    /* bmp180_init = ID read + calibration read; it also rejects 0x0000/0xFFFF words. */
    TEST_ASSERT_EQUAL(BUS_OK, bmp180_init(&baro, &i2c.bus, BOARD_ADDR_BMP180, &clk.clock));
    TEST_ASSERT_EQUAL_HEX8(BMP180_CHIP_ID, baro.chip_id);
    capture_i2c_done(&i2c);

    /* UART: CAP,bmp180_calib,OK,data=2330FB46... (AC1..MD, big-endian). */
    char hexstr[64];
    uint8_t raw[22];
    capture_md_value("i2c_all_ids_calib.md", "CAP,bmp180_calib,OK,data=", hexstr, sizeof hexstr);
    TEST_ASSERT_EQUAL(22, capture_hex(hexstr, raw, sizeof raw));
    const bmp180_calib_t *c = &baro.calib;
    TEST_ASSERT_EQUAL_INT16((int16_t)be16(&raw[0]), c->ac1);
    TEST_ASSERT_EQUAL_INT16((int16_t)be16(&raw[2]), c->ac2);
    TEST_ASSERT_EQUAL_INT16((int16_t)be16(&raw[4]), c->ac3);
    TEST_ASSERT_EQUAL_UINT16(be16(&raw[6]), c->ac4);
    TEST_ASSERT_EQUAL_UINT16(be16(&raw[8]), c->ac5);
    TEST_ASSERT_EQUAL_UINT16(be16(&raw[10]), c->ac6);
    TEST_ASSERT_EQUAL_INT16((int16_t)be16(&raw[12]), c->b1);
    TEST_ASSERT_EQUAL_INT16((int16_t)be16(&raw[14]), c->b2);
    TEST_ASSERT_EQUAL_INT16((int16_t)be16(&raw[16]), c->mb);
    TEST_ASSERT_EQUAL_INT16((int16_t)be16(&raw[18]), c->mc);
    TEST_ASSERT_EQUAL_INT16((int16_t)be16(&raw[20]), c->md);
    /* Decoded by hand from the capture, for the report: AC1 = 0x2330 = 9008. */
    TEST_ASSERT_EQUAL_INT16(9008, c->ac1);
}

/* sccb_ov7670_pid_ver: two-phase SCCB reads, no repeated START. */
static void test_sccb_ov7670_ids(void)
{
    capture_i2c_load(&i2c, "sccb_ov7670_pid_ver.txt");
    ov7670_t cam;
    TEST_ASSERT_EQUAL(BUS_OK, ov7670_init(&cam, &i2c.bus, BOARD_ADDR_OV7670));
    capture_i2c_done(&i2c);

    char pid[8], ver[8];
    capture_md_value("sccb_ov7670_pid_ver.md", "ov7670_pid,OK,id=", pid, sizeof pid);
    capture_md_value("sccb_ov7670_pid_ver.md", "ov7670_ver,OK,id=", ver, sizeof ver);
    uint8_t v;
    TEST_ASSERT_EQUAL(1, capture_hex(pid + 2, &v, 1));
    TEST_ASSERT_EQUAL_HEX8(v, cam.pid);
    TEST_ASSERT_EQUAL(1, capture_hex(ver + 2, &v, 1));
    TEST_ASSERT_EQUAL_HEX8(v, cam.ver);
}

/* i2c_bad_addr_nack: the address byte is not acknowledged -> BUS_ERR_NACK. */
static void test_bad_address_is_nack(void)
{
    capture_i2c_load(&i2c, "i2c_bad_addr_nack.txt");
    const uint8_t dummy = 0x00;
    TEST_ASSERT_EQUAL(BUS_ERR_NACK, i2c.bus.write(i2c.bus.ctx, 0x50, &dummy, 1));
    capture_i2c_done(&i2c);

    char status[16];
    capture_md_value("i2c_bad_addr_nack.md", "CAP,i2c_bad_addr,", status, sizeof status);
    TEST_ASSERT_EQUAL_STRING("NACK", status);
    TEST_ASSERT_EQUAL_STRING("NACK", bus_status_str(BUS_ERR_NACK));
}

/* spi_w25q32_jedec: 9F + three ID bytes in one CS frame. */
static void test_spi_jedec_id(void)
{
    capture_spi_load(&spi, "spi_w25q32_jedec.txt");
    w25q_t flash;
    TEST_ASSERT_EQUAL(BUS_OK, w25q_init(&flash, &spi.dev, &clk.clock));
    capture_spi_done(&spi);

    char jedec[8], got[8];
    capture_md_value("spi_w25q32_jedec.md", "w25q32_jedec,OK,jedec=", jedec, sizeof jedec);
    (void)snprintf(got, sizeof got, "%02X%02X%02X", flash.id.manufacturer, flash.id.memory_type,
                   flash.id.capacity);
    TEST_ASSERT_EQUAL_STRING(jedec, got);
}

/* spi_w25q32_wren_erase_program: WREN, erase 0x3FF000, WREN, program 16 bytes,
 * read back. Every non-status frame must match the capture byte for byte; the
 * read returns what the analyzer saw on MISO. */
static void test_spi_erase_program_read_back(void)
{
    capture_spi_load(&spi, "spi_w25q32_wren_erase_program.txt");
    spi.model_status = true;
    w25q_t flash = { .spi = &spi.dev, .clk = &clk.clock };

    uint8_t pattern[16], back[16] = { 0 };
    for (unsigned i = 0; i < sizeof pattern; i++) {
        pattern[i] = (uint8_t)(0xA0 + i);
    }
    TEST_ASSERT_EQUAL(BUS_OK, w25q_sector_erase(&flash, 0x3FF000));
    TEST_ASSERT_EQUAL(BUS_OK, w25q_page_program(&flash, 0x3FF000, pattern, sizeof pattern));
    TEST_ASSERT_EQUAL(BUS_OK, w25q_read(&flash, 0x3FF000, back, sizeof back));
    capture_spi_done(&spi);

    char expected[40];
    uint8_t want[16];
    capture_md_value("spi_w25q32_wren_erase_program.md", "read=", expected, sizeof expected);
    TEST_ASSERT_EQUAL(16, capture_hex(expected, want, sizeof want));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, back, sizeof back);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_i2c_ids_and_bmp180_calibration);
    RUN_TEST(test_sccb_ov7670_ids);
    RUN_TEST(test_bad_address_is_nack);
    RUN_TEST(test_spi_jedec_id);
    RUN_TEST(test_spi_erase_program_read_back);
    return UNITY_END();
}
