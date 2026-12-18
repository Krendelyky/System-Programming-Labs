/* regex.h is POSIX, not C11. */
#define _POSIX_C_SOURCE 200809L

#include <regex.h>
#include <string.h>

#include "board.h"
#include "fake_clock.h"
#include "fake_i2c.h"
#include "fake_spi.h"
#include "selftest.h"
#include "sensor_fixtures.h"
#include "unity.h"

#define MAX_LINES 16
#define LINE_SIZE 128

static fake_i2c_t i2c;
static fake_spi_t spi;
static fake_clock_t clk;
static fake_i2c_device_t *lsm, *gyro, *camera;
static char lines[MAX_LINES][LINE_SIZE];
static size_t line_count;

static void capture(void *ctx, const char *line)
{
    (void)ctx;
    TEST_ASSERT_TRUE(line_count < MAX_LINES);
    TEST_ASSERT_TRUE(strlen(line) < LINE_SIZE);
    strcpy(lines[line_count++], line);
}

/* A healthy stand: every device present and plausible. */
void setUp(void)
{
    static const uint8_t jedec[] = { 0xEF, 0x40, 0x16 };
    static const uint8_t one_g_on_z[] = { 0x00, 0x00, 0x00, 0x00, 0x02, 0x10 };

    line_count = 0;
    fake_clock_init(&clk);
    fake_spi_init(&spi);
    fake_spi_reply(&spi, jedec, sizeof jedec);

    fake_i2c_init(&i2c);
    (void)fixture_bmp180(&i2c);
    lsm = fake_i2c_add(&i2c, BOARD_ADDR_LSM303D);
    lsm->st_auto_increment = true;
    lsm->regs[0x0F] = 0x49;
    fake_i2c_set(lsm, 0x28, one_g_on_z, sizeof one_g_on_z);
    gyro = fake_i2c_add(&i2c, BOARD_ADDR_L3GD20);
    gyro->st_auto_increment = true;
    gyro->regs[0x0F] = 0xD4;
    camera = fake_i2c_add(&i2c, BOARD_ADDR_OV7670);
    camera->regs[0x0A] = 0x76;
    camera->regs[0x0B] = 0x73;
}

void tearDown(void) {}

static selftest_env_t env(void)
{
    return (selftest_env_t){
        .i2c = &i2c.bus, .flash = &spi.dev, .clk = &clk.clock, .print = capture,
    };
}

static unsigned run(void)
{
    const selftest_env_t e = env();
    return selftest_run(&e);
}

static const char *find_line(const char *prefix)
{
    for (size_t i = 0; i < line_count; i++) {
        if (strncmp(lines[i], prefix, strlen(prefix)) == 0) {
            return lines[i];
        }
    }
    TEST_FAIL_MESSAGE(prefix);
    return NULL;
}

/* The first six lines are the real stand output quoted in docs/contracts.md (2026-11-28). */
static void test_identification_lines_match_the_stand(void)
{
    static const char *const stand[] = {
        "SELFTEST,lsm303d,OK,id=0x49,exp=0x49",
        "SELFTEST,l3gd20,OK,id=0xD4,exp=0xD4",
        "SELFTEST,bmp180,OK,id=0x55,exp=0x55",
        "SELFTEST,ov7670_pid,OK,id=0x76,exp=0x76",
        "SELFTEST,ov7670_ver,OK,id=0x73,exp=0x73",
        "SELFTEST,w25q32,OK,jedec=EF4016,exp=EF4016",
    };
    TEST_ASSERT_EQUAL_UINT(0, run());
    for (size_t i = 0; i < sizeof stand / sizeof stand[0]; i++) {
        TEST_ASSERT_EQUAL_STRING(stand[i], lines[i]);
    }
}

static void test_data_lines_and_summary(void)
{
    TEST_ASSERT_EQUAL_UINT(0, run());
    TEST_ASSERT_EQUAL(11, line_count);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,lsm303d_acc,OK,x_mg=0,y_mg=0,z_mg=1000,acc_mg=1000",
                             lines[6]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,lsm303d_mag,OK,x_mgauss=0,y_mgauss=0,z_mgauss=0",
                             lines[7]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,l3gd20_gyro,OK,x_mdps=0,y_mdps=0,z_mdps=0", lines[8]);
    /* Datasheet example values: 15.0 degC, 69964 Pa. */
    TEST_ASSERT_EQUAL_STRING("SELFTEST,bmp180_data,OK,t_c=15.0,p_pa=69964", lines[9]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,summary,OK,pass=10,fail=0", lines[10]);
}

/* Every line must parse with the regular expression of docs/contracts.md, section 4. */
static void assert_lines_parse(void)
{
    regex_t re;
    TEST_ASSERT_EQUAL(0, regcomp(&re,
                                 "^SELFTEST,([a-z0-9_]+),(OK|FAIL|SKIP)"
                                 "((,[a-z0-9_]+=[^,[:space:]]+)*)$",
                                 REG_EXTENDED | REG_NOSUB));
    for (size_t i = 0; i < line_count; i++) {
        TEST_ASSERT_EQUAL_MESSAGE(0, regexec(&re, lines[i], 0, NULL, 0), lines[i]);
    }
    regfree(&re);
}

static void test_output_is_machine_readable(void)
{
    (void)run();
    assert_lines_parse();
    setUp();
    camera->addr = 0x30;
    lsm->regs[0x0F] = 0x00;
    (void)run();
    assert_lines_parse();
}

/* Phase 1 must put the same frames on the bus as the bring-up firmware did,
 * so boot captures in docs/captures/ stay valid. */
static void test_identification_traffic_is_unchanged(void)
{
    (void)run();
    const fake_i2c_entry_t *j = i2c.journal;
    TEST_ASSERT_TRUE(i2c.count >= 7);
    TEST_ASSERT_EQUAL(I2C_OP_WRITE_READ, j[0].op);
    TEST_ASSERT_EQUAL_HEX8(0x1D, j[0].addr);
    TEST_ASSERT_EQUAL_HEX8(0x0F, j[0].reg);
    TEST_ASSERT_EQUAL(I2C_OP_WRITE_READ, j[1].op);
    TEST_ASSERT_EQUAL_HEX8(0x6B, j[1].addr);
    TEST_ASSERT_EQUAL_HEX8(0x0F, j[1].reg);
    TEST_ASSERT_EQUAL(I2C_OP_WRITE_READ, j[2].op);
    TEST_ASSERT_EQUAL_HEX8(0x77, j[2].addr);
    TEST_ASSERT_EQUAL_HEX8(0xD0, j[2].reg);
    for (size_t k = 3; k < 7; k += 2) {
        TEST_ASSERT_EQUAL(I2C_OP_WRITE, j[k].op);
        TEST_ASSERT_EQUAL_HEX8(0x21, j[k].addr);
        TEST_ASSERT_EQUAL(I2C_OP_READ, j[k + 1].op);
    }
    TEST_ASSERT_EQUAL_HEX8(0x0A, j[3].data[0]);
    TEST_ASSERT_EQUAL_HEX8(0x0B, j[5].data[0]);
    TEST_ASSERT_EQUAL(1, spi.count);
    TEST_ASSERT_EQUAL_HEX8(0x9F, spi.journal[0].mosi[0]);
}

static void test_missing_camera_does_not_stop_the_others(void)
{
    camera->addr = 0x30; /* no XCLK: the camera never ACKs */
    TEST_ASSERT_EQUAL_UINT(2, run());
    TEST_ASSERT_EQUAL_STRING("SELFTEST,ov7670_pid,FAIL,id=0x00,exp=0x76,err=NACK", lines[3]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,ov7670_ver,FAIL,id=0x00,exp=0x73,err=NACK", lines[4]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,summary,FAIL,pass=8,fail=2", lines[line_count - 1]);
}

static void test_unexpected_id_skips_the_data_check(void)
{
    lsm->regs[0x0F] = 0x33; /* LSM303AGR */
    TEST_ASSERT_EQUAL_UINT(1, run());
    TEST_ASSERT_EQUAL_STRING("SELFTEST,lsm303d,FAIL,id=0x33,exp=0x49,err=ID", lines[0]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,lsm303d_acc,SKIP", find_line("SELFTEST,lsm303d_acc"));
    TEST_ASSERT_EQUAL_STRING("SELFTEST,lsm303d_mag,SKIP", find_line("SELFTEST,lsm303d_mag"));
    TEST_ASSERT_EQUAL_STRING("SELFTEST,summary,FAIL,pass=7,fail=1", lines[line_count - 1]);
}

static void test_every_missing_sensor_is_reported(void)
{
    gyro->addr = 0x50;
    fake_i2c_fail_at(&i2c, 2, BUS_ERR_TIMEOUT); /* BMP180 ID read */
    static const uint8_t blank[] = { 0xFF, 0xFF, 0xFF };
    fake_spi_reply(&spi, blank, sizeof blank);
    TEST_ASSERT_EQUAL_UINT(3, run());
    TEST_ASSERT_EQUAL_STRING("SELFTEST,l3gd20,FAIL,id=0x00,exp=0xD4,err=NACK", lines[1]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,bmp180,FAIL,id=0x00,exp=0x55,err=TIMEOUT", lines[2]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,w25q32,FAIL,jedec=FFFFFF,exp=EF4016,err=ID", lines[5]);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,l3gd20_gyro,SKIP", find_line("SELFTEST,l3gd20_gyro"));
    TEST_ASSERT_EQUAL_STRING("SELFTEST,bmp180_data,SKIP", find_line("SELFTEST,bmp180_data"));
}

static void test_implausible_acceleration_is_data_error(void)
{
    static const uint8_t zero[6] = { 0 };
    fake_i2c_set(lsm, 0x28, zero, sizeof zero);
    TEST_ASSERT_EQUAL_UINT(1, run());
    TEST_ASSERT_EQUAL_STRING("SELFTEST,lsm303d_acc,FAIL,x_mg=0,y_mg=0,z_mg=0,acc_mg=0,err=DATA",
                             find_line("SELFTEST,lsm303d_acc"));
}

static void test_bus_error_during_data_phase(void)
{
    /* Phase 1 uses 7 I2C transactions; the 8th is the LSM303D ID read of init. */
    fake_i2c_fail_at(&i2c, 7, BUS_ERR_IO);
    TEST_ASSERT_EQUAL_UINT(2, run());
    TEST_ASSERT_NOT_NULL(strstr(find_line("SELFTEST,lsm303d_acc"), ",err=IO"));
    TEST_ASSERT_NOT_NULL(strstr(find_line("SELFTEST,lsm303d_mag"), ",err=IO"));
}

static void test_gyro_init_error(void)
{
    gyro->regs[0x0F] = 0xD4;
    /* LSM303D init: ID read, 5 register writes, 2 reads that drop a stale sample. */
    fake_i2c_fail_at(&i2c, 7 + 1 + 7 + 2, BUS_ERR_NACK); /* L3GD20 ID read inside init */
    TEST_ASSERT_EQUAL_UINT(1, run());
    TEST_ASSERT_NOT_NULL(strstr(find_line("SELFTEST,l3gd20_gyro"), "FAIL"));
}

static void test_out_of_range_pressure_is_data_error(void)
{
    fake_i2c_device_t *bmp = &i2c.devices[0];
    bmp->regs[0xAA] = 0x7F; /* AC1 far off: the computed pressure leaves 300..1100 hPa */
    TEST_ASSERT_EQUAL_UINT(1, run());
    TEST_ASSERT_NOT_NULL(strstr(find_line("SELFTEST,bmp180_data"), ",err=DATA"));
}

/* Datasheet calibration with UT = 25000 (0x61A8): b5 = -1938 -> T = -121 = -12.1 degC. */
static void cold_bmp180_on_write(fake_i2c_t *fake, fake_i2c_device_t *dev,
                                 const uint8_t *data, size_t len)
{
    (void)fake;
    static const uint8_t ut[] = { 0x61, 0xA8, 0x00 };
    static const uint8_t up[] = { 0x5D, 0x23, 0x00 };
    if (dev->addr == BOARD_ADDR_BMP180 && len == 2U && data[0] == 0xF4) {
        fake_i2c_set(dev, 0xF6, data[1] == 0x2E ? ut : up, 3);
    }
}

static void test_negative_temperature_format(void)
{
    i2c.on_write = cold_bmp180_on_write;
    (void)run();
    TEST_ASSERT_NOT_NULL(strstr(find_line("SELFTEST,bmp180_data"), ",t_c=-12.1,"));
}

static void test_scan_lists_acknowledging_addresses(void)
{
    const selftest_env_t e = env();
    TEST_ASSERT_EQUAL_UINT(4, selftest_scan_i2c(&e));
    TEST_ASSERT_EQUAL_STRING("[INIT] Scanning I2C sensor bus...", lines[0]);
    TEST_ASSERT_EQUAL_STRING("  -> Found I2C device at 0x1D", lines[1]);
    TEST_ASSERT_EQUAL_STRING("  -> Found I2C device at 0x21", lines[2]);
    TEST_ASSERT_EQUAL_STRING("  -> Found I2C device at 0x6B", lines[3]);
    TEST_ASSERT_EQUAL_STRING("  -> Found I2C device at 0x77", lines[4]);
    TEST_ASSERT_EQUAL(0x77 - 0x08 + 1, i2c.count);
}

static void test_scan_of_empty_bus_warns(void)
{
    fake_i2c_init(&i2c);
    const selftest_env_t e = env();
    TEST_ASSERT_EQUAL_UINT(0, selftest_scan_i2c(&e));
    TEST_ASSERT_EQUAL_STRING("  -> [WARN] No I2C ACK received (check wiring)", lines[1]);
}

/* LR5: the start-up splits the self-test between I2cBus and the Journal: the
 * same lines, the w25q32 line after the data lines, the same counts. */
static void test_the_parts_of_the_start_up_add_up(void)
{
    const selftest_env_t e = env();
    selftest_count_t c = { 0U, 0U };
    selftest_run_i2c(&e, &c);
    TEST_ASSERT_EQUAL(9, line_count); /* 5 IDs and 4 data lines */
    TEST_ASSERT_EQUAL_STRING("SELFTEST,bmp180_data,OK,t_c=15.0,p_pa=69964", lines[8]);
    selftest_run_flash(&e, &c);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,w25q32,OK,jedec=EF4016,exp=EF4016", lines[9]);
    selftest_summary(&e, &c);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,summary,OK,pass=10,fail=0", lines[10]);
    TEST_ASSERT_EQUAL_UINT(0, c.fail);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_identification_lines_match_the_stand);
    RUN_TEST(test_the_parts_of_the_start_up_add_up);
    RUN_TEST(test_data_lines_and_summary);
    RUN_TEST(test_output_is_machine_readable);
    RUN_TEST(test_identification_traffic_is_unchanged);
    RUN_TEST(test_missing_camera_does_not_stop_the_others);
    RUN_TEST(test_unexpected_id_skips_the_data_check);
    RUN_TEST(test_every_missing_sensor_is_reported);
    RUN_TEST(test_implausible_acceleration_is_data_error);
    RUN_TEST(test_bus_error_during_data_phase);
    RUN_TEST(test_gyro_init_error);
    RUN_TEST(test_out_of_range_pressure_is_data_error);
    RUN_TEST(test_negative_temperature_format);
    RUN_TEST(test_scan_lists_acknowledging_addresses);
    RUN_TEST(test_scan_of_empty_bus_warns);
    return UNITY_END();
}
