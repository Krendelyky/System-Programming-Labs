#include <string.h>

#include "board.h"
#include "cli.h"
#include "fake_flash.h"
#include "fake_board.h"
#include "marker.h"
#include "metrics.h"
#include "fake_os.h"
#include "sensor_fixtures.h"
#include "unity.h"

static fake_i2c_device_t *camera;
static fake_flash_t chip;
static w25q_t flash;
static settings_t settings;
static events_t events;
static monitor_t monitor;
static journal_t journal;
static sched_t sched;
static sched_task_t no_tasks[1];
static snapshot_t snapshot;
static sensors_t sensors;
static button_t button;

static void bind_product(void)
{
    fake_flash_init(&chip);
    flash = (w25q_t){ .spi = &chip.dev, .clk = board_clock() };
    settings_defaults(&settings);
    events_init(&events, 1);
    monitor_init(&monitor, &settings.cfg, &events);
    TEST_ASSERT_EQUAL(BUS_OK, journal_init(&journal, &chip.dev, board_clock()));
    sched_init(&sched, no_tasks, 0, board_clock(), board_micros);
    snapshot_init(&snapshot);
    memset(&sensors, 0, sizeof sensors);
    button_init(&button);
    const cli_product_t product = {
        .settings = &settings, .monitor = &monitor, .flash = &flash, .journal = &journal,
        .sched = &sched, .snapshot = &snapshot, .sensors = &sensors, .events = &events,
        .button = &button,
    };
    cli_bind(&product);
}

/* The stand of docs/pinout.md on fake buses. */
void setUp(void)
{
    fake_board_reset();
    cli_bind(NULL);
    (void)fixture_bmp180(&fake_board_i2c);
    fake_i2c_device_t *lsm = fake_i2c_add(&fake_board_i2c, BOARD_ADDR_LSM303D);
    lsm->regs[0x0F] = 0x49;
    fake_i2c_device_t *gyro = fake_i2c_add(&fake_board_i2c, BOARD_ADDR_L3GD20);
    gyro->regs[0x0F] = 0xD4;
    camera = fake_i2c_add(&fake_board_i2c, BOARD_ADDR_OV7670);
    camera->regs[0x0A] = 0x76;
    camera->regs[0x0B] = 0x73;
}

void tearDown(void) {}

static const char *out(void)
{
    return fake_board_console;
}

static void test_help(void)
{
    cli_exec("help");
    TEST_ASSERT_EQUAL_STRING(
        "commands: help, selftest, i2c, sccb, spi_id, spi_write, bad_addr,\r\n"
        "          spi_slow (/32), spi_fast (/4), cam_clk <0..63>, snap, cam_exp,\r\n"
        "          uart\r\n"
        "          config, mode cargo|site, set <name> <value>, arm, disarm,\r\n"
        "          seal <password>, unseal <password>\r\n"
        "          log, dump <n>, stats, stats_reset, mem, tasks, trace, swcost, tickcost\r\n",
        out());
}

static void test_tasks_lists_every_task(void)
{
    os_task_t imu = os_task_create(NULL, "imu", 384, 6, NULL);
    os_task_t console = os_task_create(NULL, "console", 768, 2, NULL);
    imu->cpu_us = 1500000;
    imu->stack_free_words = 200;
    console->stack_free_words = 500;
    console->cpu_us = 20;
    fake_board_clock.now_ms = 10000;
    cli_exec("tasks");
    TEST_ASSERT_EQUAL_STRING(
        "TASKS n=2 t_us=10000000\r\n"
        "TASK name=imu num=1 prio=6 state=B cpu_us=1500000 cpu_pct=15.0\r\n"
        "TASK name=console num=2 prio=2 state=B cpu_us=20 cpu_pct=0.0\r\n"
        "STACK name=imu size=1536 used=736 free=800\r\n"
        "STACK name=console size=3072 used=1072 free=2000\r\n"
        "STACK name=total size=4608 used=1808 free=2800\r\n",
        out());
}

static void test_trace_prints_the_switches_by_name(void)
{
    (void)os_task_create(NULL, "imu", 384, 6, NULL);
    (void)os_task_create(NULL, "console", 768, 2, NULL);
    fake_os_trace[0] = (os_switch_t){ .t_us = 5000, .number = 2 };
    fake_os_trace[1] = (os_switch_t){ .t_us = 5100, .number = 1 };
    fake_os_trace[2] = (os_switch_t){ .t_us = 6000, .number = 9 };
    fake_os_trace_len = 3;
    fake_os_switches = 77;
    cli_exec("trace");
    TEST_ASSERT_EQUAL_STRING("TRACE n=3 span_us=1000 switches=77\r\n"
                             "TRACE t_us=0 task=console\r\n"
                             "TRACE t_us=100 task=imu\r\n"
                             "TRACE t_us=1000 task=gone\r\n",
                             out());
}

static void test_tickcost_reports_the_tick_interrupt(void)
{
    fake_os_tick_cost = (os_tick_cost_t){ .count = 1000, .min_cycles = 100, .max_cycles = 400,
                                          .sum_cycles = 180000 };
    cli_exec("tickcost");
    TEST_ASSERT_EQUAL_STRING("TICK n=1000 min_cycles=100 avg_cycles=180 max_cycles=400 "
                             "avg_ns=2142 max_ns=4761 cpu_ppm=2142\r\n",
                             out());
}

static unsigned wakes;

/* The probe runs inside os_notify(), 100 cycles later, 200 for the last one. */
static void wake_probe(os_task_t t)
{
    (void)t;
    fake_board_cycles += ++wakes == 100U ? 200U : 100U;
    metrics_probe_woken();
}

static void test_swcost_times_the_wake_up(void)
{
    metrics_start();
    wakes = 0;
    fake_os_on_notify = wake_probe;
    cli_exec("swcost");
    TEST_ASSERT_EQUAL_STRING("SWITCH n=100 min_cycles=100 avg_cycles=101 max_cycles=200 "
                             "min_ns=1190 avg_ns=1202 max_ns=2380\r\n",
                             out());
    /* The console's own pulse, 100 samples, the tail of the console's hold. */
    TEST_ASSERT_EQUAL_INT(0, fake_board_marker.level);
    unsigned rises = 0;
    for (unsigned k = 0; k < fake_board_marker.writes; k++) {
        rises += fake_board_marker.log[k] == 1 && (k == 0 || fake_board_marker.log[k - 1] == 0);
    }
    TEST_ASSERT_EQUAL_UINT(102, rises);
}

static void test_swcost_keeps_the_pulse_of_another_hold(void)
{
    metrics_start();
    wakes = 0;
    fake_os_on_notify = wake_probe;
    marker_hold(); /* an incident waiting for its picture */
    cli_exec("swcost");
    TEST_ASSERT_EQUAL_INT(1, fake_board_marker.level);
    for (unsigned k = 0; k < fake_board_marker.writes; k++) {
        TEST_ASSERT_EQUAL_INT(1, fake_board_marker.log[k]);
    }
    marker_release();
}

/* Marker high for exactly the duration of the command (analyzer trigger). */
static void test_marker_frames_every_command(void)
{
    cli_exec("uart");
    TEST_ASSERT_EQUAL(2, fake_board_marker.writes);
    TEST_ASSERT_EQUAL(1, fake_board_marker.log[0]);
    TEST_ASSERT_EQUAL(0, fake_board_marker.log[1]);
    TEST_ASSERT_EQUAL_STRING("CAP,uart,OK,text=UART 0123456789 ABCDEF\r\n", out());
}

/* Same transactions as capture i2c_all_ids_calib: 3 ID reads + 22-byte read from 0xAA. */
static void test_i2c_ids_and_calibration(void)
{
    cli_exec("i2c");
    TEST_ASSERT_EQUAL_STRING(
        "SELFTEST,lsm303d,OK,id=0x49,exp=0x49\r\n"
        "SELFTEST,l3gd20,OK,id=0xD4,exp=0xD4\r\n"
        "SELFTEST,bmp180,OK,id=0x55,exp=0x55\r\n"
        "CAP,bmp180_calib,OK,data=0198FFB8C7D17FE57FF55A71182E00048000DDF90B34\r\n",
        out());
    TEST_ASSERT_EQUAL(4, fake_board_i2c.count);
    TEST_ASSERT_EQUAL_HEX8(0xAA, fake_board_i2c.journal[3].reg);
    TEST_ASSERT_EQUAL(22, fake_board_i2c.journal[3].len);
}

static void test_i2c_calibration_read_failure(void)
{
    fake_i2c_fail_at(&fake_board_i2c, 3, BUS_ERR_TIMEOUT);
    cli_exec("i2c");
    TEST_ASSERT_NOT_NULL(strstr(out(), "CAP,bmp180_calib,FAIL,data=0000"));
}

static void test_sccb(void)
{
    cli_exec("sccb");
    TEST_ASSERT_EQUAL_STRING("SELFTEST,ov7670_pid,OK,id=0x76,exp=0x76\r\n"
                             "SELFTEST,ov7670_ver,OK,id=0x73,exp=0x73\r\n",
                             out());
}

static void test_selftest_command(void)
{
    cli_exec("selftest");
    TEST_ASSERT_NOT_NULL(strstr(out(), "SELFTEST,summary,"));
}

static void test_spi_id(void)
{
    static const uint8_t id[] = { 0xEF, 0x40, 0x16 };
    fake_spi_reply(&fake_board_spi, id, sizeof id);
    cli_exec("spi_id");
    TEST_ASSERT_EQUAL_STRING("CAP,w25q32_jedec,OK,jedec=EF4016\r\n", out());
}

static void test_spi_id_wrong_chip(void)
{
    static const uint8_t id[] = { 0xEF, 0x40, 0x17 };
    fake_spi_reply(&fake_board_spi, id, sizeof id);
    cli_exec("spi_id");
    TEST_ASSERT_EQUAL_STRING("CAP,w25q32_jedec,FAIL,jedec=EF4017\r\n", out());
}

/* Status bytes the driver reads during erase + program, then the 16 data bytes. */
static void flash_replies(uint8_t first_data_byte)
{
    uint8_t r[6 + 16] = { 0x00, 0x02, 0x00, 0x00, 0x02, 0x00 };
    for (unsigned i = 0; i < 16; i++) {
        r[6 + i] = (uint8_t)(first_data_byte + i);
    }
    fake_spi_reply(&fake_board_spi, r, sizeof r);
}

static void test_spi_write_round_trip(void)
{
    flash_replies(0xA0);
    cli_exec("spi_write");
    TEST_ASSERT_EQUAL_STRING(
        "CAP,w25q32_write,OK,addr=0x3FF000,read=A0A1A2A3A4A5A6A7A8A9AAABACADAEAF\r\n", out());
    /* Erase and program both target the last sector. */
    static const uint8_t erase[] = { 0x20, 0x3F, 0xF0, 0x00 };
    static const uint8_t program[] = { 0x02, 0x3F, 0xF0, 0x00, 0xA0, 0xA1 };
    TEST_ASSERT_EQUAL_HEX8_ARRAY(erase, fake_board_spi.journal[3].mosi, 4);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(program, fake_board_spi.journal[8].mosi, 6);
}

static void test_spi_write_mismatch_is_data_error(void)
{
    flash_replies(0xB0);
    cli_exec("spi_write");
    TEST_ASSERT_EQUAL_STRING("CAP,w25q32_write,FAIL,addr=0x3FF000,"
                             "read=B0B1B2B3B4B5B6B7B8B9BABBBCBDBEBF,err=DATA\r\n",
                             out());
}

static void test_bad_addr_is_nack(void)
{
    cli_exec("bad_addr");
    TEST_ASSERT_EQUAL_STRING("CAP,i2c_bad_addr,NACK,addr=0x50,err=NACK\r\n", out());
    TEST_ASSERT_EQUAL_HEX8(0x50, fake_board_i2c.journal[0].addr);
}

static void test_bad_addr_unexpected_ack(void)
{
    (void)fake_i2c_add(&fake_board_i2c, 0x50);
    cli_exec("bad_addr");
    TEST_ASSERT_EQUAL_STRING("CAP,i2c_bad_addr,UNEXPECTED_ACK,addr=0x50,err=OK\r\n", out());
}

static void test_spi_speed(void)
{
    cli_exec("spi_slow");
    TEST_ASSERT_EQUAL_UINT16(32, fake_board_spi_div);
    cli_exec("spi_fast");
    TEST_ASSERT_EQUAL_UINT16(4, fake_board_spi_div);
    TEST_ASSERT_EQUAL_STRING("CAP,spi2_speed,OK,prescaler=32\r\nCAP,spi2_speed,OK,prescaler=4\r\n",
                             out());
}

static void test_cam_clk_writes_and_verifies_clkrc(void)
{
    cli_exec("cam_clk 15");
    TEST_ASSERT_EQUAL_STRING("CAP,ov7670_clkrc,OK,clkrc=0x0F\r\n", out());
    TEST_ASSERT_EQUAL_HEX8(0x0F, camera->regs[0x11]);
}

static void test_cam_clk_rejects_bad_values(void)
{
    cli_exec("cam_clk 64");
    cli_exec("cam_clk x");
    TEST_ASSERT_EQUAL_STRING("CAP,ov7670_clkrc,FAIL,err=PARAM\r\nCAP,ov7670_clkrc,FAIL,err=PARAM\r\n",
                             out());
    TEST_ASSERT_EQUAL(0, fake_board_i2c.count);
}

static void test_cam_clk_silent_camera(void)
{
    camera->addr = 0x30;
    cli_exec("cam_clk 1");
    TEST_ASSERT_EQUAL_STRING("CAP,ov7670_clkrc,FAIL,clkrc=0x00\r\n", out());
}

static void test_snap_dumps_a_160x120_frame(void)
{
    fake_board_camera_fill = 0xA5;
    cli_exec("snap");
    TEST_ASSERT_EQUAL(1, fake_board_captures);
    TEST_ASSERT_NOT_NULL(strstr(out(), "CAP,cam_snap,OK,w=160,h=120,wait_us=120000,"
                                       "frame_us=389600,lines=480,bytes_min=1280,"
                                       "bytes_max=1280,vsync_glitch=0,err=OK\r\nIMG,160,120\r\n"));
    /* 120 rows of 160 pixels as hex, then the end marker. */
    char row[2 * 160 + 3];
    for (unsigned i = 0; i < 160; i++) {
        memcpy(&row[2 * i], "A5", 2);
    }
    memcpy(&row[2 * 160], "\r\n", 3);
    const char *p = strstr(out(), "IMG,160,120\r\n") + strlen("IMG,160,120\r\n");
    for (unsigned r = 0; r < 120; r++) {
        TEST_ASSERT_EQUAL_INT(0, strncmp(p, row, strlen(row)));
        p += strlen(row);
    }
    TEST_ASSERT_EQUAL_STRING("IMG_END\r\n", p);
}

static void test_snap_failure_prints_no_image(void)
{
    fake_board_camera_status = BUS_ERR_TIMEOUT;
    cli_exec("snap");
    TEST_ASSERT_EQUAL_STRING("CAP,cam_snap,FAIL,w=160,h=120,wait_us=0,frame_us=0,lines=0,"
                             "bytes_min=0,bytes_max=0,vsync_glitch=0,err=TIMEOUT\r\n",
                             out());
}

static void test_cam_exp_prints_exposure_gain_and_product(void)
{
    camera->regs[0x07] = 0x00; /* exposure 0x0200 = 512 rows */
    camera->regs[0x10] = 0x80;
    camera->regs[0x04] = 0x00;
    camera->regs[0x03] = 0x00; /* gain 0x018 = (16 + 8) * 2 = 48 */
    camera->regs[0x00] = 0x18;
    cli_exec("cam_exp");
    TEST_ASSERT_EQUAL_STRING(
        "CAP,cam_exp,OK,exposure=512,gain=0x018,gain_x16=48,product=24576\r\n", out());
}

static void test_cam_exp_silent_camera(void)
{
    camera->addr = 0x30;
    cli_exec("cam_exp");
    TEST_ASSERT_EQUAL_STRING("CAP,cam_exp,FAIL,exposure=0,gain=0x000,gain_x16=16,product=0\r\n",
                             out());
}

static void test_unknown_and_empty(void)
{
    cli_exec("");
    cli_exec("reboot");
    TEST_ASSERT_EQUAL_STRING("unknown command: reboot (try help)\r\n", out());
}

static void poll_all(void)
{
    for (int i = 0; i < 64; i++) {
        cli_poll();
    }
}

static void test_start_prints_prompt(void)
{
    cli_start();
    TEST_ASSERT_EQUAL_STRING("\r\nconsole ready, type help\r\n> ", out());
}

/* CR LF counts once; backspace edits; the line is echoed only on Enter. */
static void test_poll_line_editing(void)
{
    cli_start();
    fake_board_reset();
    fake_board_type("uarx\bt\r\n");
    poll_all();
    TEST_ASSERT_EQUAL_STRING("uart\r\nCAP,uart,OK,text=UART 0123456789 ABCDEF\r\n> ", out());
}

static void test_poll_ignores_control_bytes_and_overflow(void)
{
    cli_start();
    fake_board_reset();
    fake_board_type("\x01\x7f");
    fake_board_type("0123456789012345678901234567890123456789\r");
    poll_all();
    /* The buffer takes 31 characters: a longer line is not run at all. */
    TEST_ASSERT_EQUAL_STRING("line too long, ignored\r\n> ", out());

    /* Erased back to a fitting length, it runs again. */
    fake_board_reset();
    fake_board_type("uart                             "); /* 33 characters */
    for (int i = 0; i < 29; i++) {
        fake_board_type("\b");
    }
    fake_board_type("\r");
    poll_all();
    TEST_ASSERT_NOT_NULL(strstr(out(), "CAP,uart,OK"));
}

static void test_poll_without_input_does_not_wait(void)
{
    TEST_ASSERT_FALSE(cli_poll());
    TEST_ASSERT_EQUAL_STRING("", out());
    TEST_ASSERT_EQUAL_UINT32(0, fake_board_clock.now_ms);
}

/* Two typed lines: the second one waits for the next pass of the main loop. */
static void test_poll_runs_one_command_per_pass(void)
{
    cli_start();
    fake_board_reset();
    fake_board_type("uart\ruart\r");
    TEST_ASSERT_TRUE(cli_poll());
    TEST_ASSERT_EQUAL(2, fake_board_marker.writes);
    TEST_ASSERT_TRUE(cli_poll());
    TEST_ASSERT_EQUAL(4, fake_board_marker.writes);
}

static void clear(void)
{
    fake_board_console_len = 0;
    fake_board_console[0] = '\0';
    fake_board_marker.writes = 0;
}

static void test_product_commands_need_the_application(void)
{
    cli_exec("arm");
    TEST_ASSERT_EQUAL_STRING("CFG,FAIL,err=UNAVAILABLE\r\n", out());
}

static void test_config_lists_state_and_thresholds(void)
{
    bind_product();
    cli_exec("config");
    TEST_ASSERT_NOT_NULL(strstr(out(), "CFG,OK,mode=cargo,armed=1,sealed=0\r\nCFG,shock_mg=3000\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out(), "CFG,door_mgauss=150\r\n"));
}

static void test_changes_are_applied_and_stored(void)
{
    bind_product();
    cli_exec("mode site");
    clear();
    cli_exec("set temp_min_dc -50");
    clear();
    monitor.tilt.has_reference = true;
    cli_exec("disarm");
    TEST_ASSERT_EQUAL_STRING("CFG,OK,mode=site,armed=0,sealed=0\r\n", out());
    TEST_ASSERT_FALSE(monitor.tilt.has_reference);
    clear();
    cli_exec("arm");
    TEST_ASSERT_TRUE(settings.cfg.armed);
    settings_t loaded;
    TEST_ASSERT_EQUAL(BUS_OK, settings_load(&loaded, &flash));
    TEST_ASSERT_EQUAL(MODE_SITE, loaded.cfg.mode);
    TEST_ASSERT_EQUAL_INT32(-50, loaded.cfg.temp_min_dc);
    TEST_ASSERT_TRUE(loaded.cfg.armed);
}

static void test_bad_values_are_rejected(void)
{
    bind_product();
    cli_exec("set shock_mg 100");
    cli_exec("set shock_mg 3g");
    cli_exec("set speed 3");
    cli_exec("set shock_mg");
    cli_exec("set temp_min_dc 90");
    cli_exec("mode moon");
    TEST_ASSERT_EQUAL_STRING("CFG,FAIL,err=RANGE\r\nCFG,FAIL,err=RANGE\r\nCFG,FAIL,err=UNKNOWN\r\n"
                             "CFG,FAIL,err=UNKNOWN\r\nCFG,FAIL,err=RANGE\r\nCFG,FAIL,err=UNKNOWN\r\n",
                             out());
    TEST_ASSERT_EQUAL_INT32(3000, settings.cfg.shock_mg);
}

/* PRD test of FR-11: sealed, a wrong password is refused. */
static void test_seal_blocks_changes_until_the_right_password(void)
{
    bind_product();
    cli_exec("unseal anything"); /* nothing sealed: no success for any password */
    TEST_ASSERT_EQUAL_STRING("CFG,FAIL,err=NOT_SEALED\r\n", out());
    clear();
    cli_exec("seal abc");
    TEST_ASSERT_EQUAL_STRING("CFG,FAIL,err=PASSWORD\r\n", out());
    cli_exec("seal secret1");
    clear();
    cli_exec("disarm");
    cli_exec("mode site");
    cli_exec("set shock_mg 4000");
    cli_exec("seal other1");
    cli_exec("unseal secret2");
    TEST_ASSERT_EQUAL_STRING("CFG,FAIL,err=SEALED\r\nCFG,FAIL,err=SEALED\r\nCFG,FAIL,err=SEALED\r\n"
                             "CFG,FAIL,err=SEALED\r\nCFG,FAIL,err=PASSWORD\r\n",
                             out());
    settings_t loaded; /* the seal survives a power cycle */
    TEST_ASSERT_EQUAL(BUS_OK, settings_load(&loaded, &flash));
    TEST_ASSERT_TRUE(loaded.sealed);
    clear();
    cli_exec("unseal secret1");
    TEST_ASSERT_EQUAL_STRING("CFG,OK,mode=cargo,armed=1,sealed=0\r\n", out());
}

static void test_passwords_are_not_echoed(void)
{
    bind_product();
    cli_start();
    clear();
    fake_board_type("seal topsecret\r");
    poll_all();
    clear();
    fake_board_type("unseal topsecret\r");
    poll_all();
    TEST_ASSERT_NOT_NULL(strstr(out(), "unseal ****\r\n"));
    TEST_ASSERT_NULL(strstr(out(), "topsecret"));
}

static void test_a_flash_failure_is_reported(void)
{
    bind_product();
    chip.ops_until_failure = 0;
    cli_exec("disarm");
    TEST_ASSERT_EQUAL_STRING("CFG,WARN,not stored,err=IO\r\nCFG,OK,mode=cargo,armed=0,sealed=0\r\n",
                             out());
}

static void write_record(int32_t value, const uint8_t *image, size_t len)
{
    const event_t e = { .type = EVENT_SHOCK, .boot = 1, .t_us = 1500000, .value = value };
    TEST_ASSERT_TRUE(journal_add(&journal, &e, image, len));
    for (int i = 0; i < 200 && !journal_idle(&journal); i++) {
        (void)journal_task(&journal);
    }
}

static void test_log_lists_newest_first(void)
{
    bind_product();
    write_record(3100, NULL, 0);
    write_record(4200, NULL, 0);
    cli_exec("log");
    TEST_ASSERT_EQUAL_STRING(
        "LOG,count=2\r\n"
        "LOG,n=0,seq=2,image=0,EVT t_us=1500000 name=shock boot=1 value=4200\r\n"
        "LOG,n=1,seq=1,image=0,EVT t_us=1500000 name=shock boot=1 value=3100\r\n",
        out());
}

static void test_dump_prints_the_snapshot_and_checks_it(void)
{
    bind_product();
    static uint8_t image[40];
    for (unsigned i = 0; i < sizeof image; i++) {
        image[i] = (uint8_t)i;
    }
    write_record(1, image, sizeof image);
    cli_exec("dump 0");
    TEST_ASSERT_NOT_NULL(strstr(out(), "DUMP,n=0,len=40,crc="));
    TEST_ASSERT_NOT_NULL(strstr(
        out(), "D,00000,000102030405060708090A0B0C0D0E0F101112131415161718191A1B1C1D1E1F\r\n"
               "D,00020,2021222324252627\r\nDUMP,end,OK\r\n"));
    /* A bit that rotted in the flash is reported. */
    fake_flash_memory()[W25Q_SECTOR_SIZE + 3] = 0;
    clear();
    cli_exec("dump 0");
    TEST_ASSERT_NOT_NULL(strstr(out(), "DUMP,end,DATA\r\n"));
    clear();
    cli_exec("dump 7");
    cli_exec("dump x");
    TEST_ASSERT_EQUAL_STRING("DUMP,FAIL,err=PARAM\r\nDUMP,FAIL,err=PARAM\r\n", out());
}

static void test_stats_and_reset(void)
{
    bind_product();
    fake_board_overflows = 3;
    cli_exec("stats");
    TEST_ASSERT_NULL(strstr(out(), "name=loop")); /* LR4: no super loop */
    TEST_ASSERT_NOT_NULL(strstr(out(), "LOAD pct=0 max_pct=0\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out(), "COUNT sensor_errors=0 events_dropped=0 rx_lost=3\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out(), "COUNT snap_taken=0 "));
    clear();
    cli_exec("stats_reset");
    TEST_ASSERT_EQUAL_STRING("STAT,reset\r\n", out());
}

/* Button counters: one press handled, one lost while it waited, one bounce. */
static void test_stats_count_button_presses(void)
{
    bind_product();
    button_edge(&button, 1000000, true);
    button_edge(&button, 1010000, true); /* bounce */
    button_edge(&button, 1200000, false);
    button_edge(&button, 1400000, true); /* the first one is still waiting */
    uint64_t t;
    uint32_t latency;
    TEST_ASSERT_TRUE(button_take(&button, 1250000, &t, &latency));
    cli_exec("stats");
    TEST_ASSERT_NOT_NULL(strstr(out(), "COUNT button_presses=2 button_handled=1 button_lost=1 "
                                       "button_bounces=1 button_latency_max_us=250000\r\n"));
}

/* Without a button the stats have no button line. */
static void test_stats_without_button(void)
{
    bind_product();
    const cli_product_t product = {
        .settings = &settings, .monitor = &monitor, .flash = &flash, .journal = &journal,
        .sched = &sched, .snapshot = &snapshot, .sensors = &sensors, .events = &events,
    };
    cli_bind(&product);
    cli_exec("stats");
    TEST_ASSERT_NULL(strstr(out(), "button_"));
}

/* mem prints what the board measured; it needs no product. */
static void test_mem(void)
{
    fake_board_mem = (board_mem_t){ .static_bytes = 61234, .heap_bytes = 0,
                                    .stack_reserved = 1024, .stack_used = 2104,
                                    .stack_free = 63000 };
    fake_os_heap_free = 9000;
    fake_os_heap_min_free = 8000;
    cli_exec("mem");
    TEST_ASSERT_EQUAL_STRING(
        "MEM static=61234 heap=0 stack_reserved=1024 stack_used=2104 stack_free=63000\r\n"
        "HEAP total=32768 free=9000 min_ever_free=8000\r\n",
        out());
}

static void test_reports_need_the_application_and_a_flash(void)
{
    cli_exec("log");
    TEST_ASSERT_EQUAL_STRING("CFG,FAIL,err=UNAVAILABLE\r\n", out());
    bind_product();
    journal.ok = false;
    clear();
    cli_exec("log");
    cli_exec("dump 0");
    TEST_ASSERT_EQUAL_STRING("LOG,FAIL,err=UNAVAILABLE\r\nDUMP,FAIL,err=PARAM\r\n", out());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_help);
    RUN_TEST(test_tasks_lists_every_task);
    RUN_TEST(test_trace_prints_the_switches_by_name);
    RUN_TEST(test_tickcost_reports_the_tick_interrupt);
    RUN_TEST(test_swcost_times_the_wake_up);
    RUN_TEST(test_swcost_keeps_the_pulse_of_another_hold);
    RUN_TEST(test_marker_frames_every_command);
    RUN_TEST(test_i2c_ids_and_calibration);
    RUN_TEST(test_i2c_calibration_read_failure);
    RUN_TEST(test_sccb);
    RUN_TEST(test_selftest_command);
    RUN_TEST(test_spi_id);
    RUN_TEST(test_spi_id_wrong_chip);
    RUN_TEST(test_spi_write_round_trip);
    RUN_TEST(test_spi_write_mismatch_is_data_error);
    RUN_TEST(test_bad_addr_is_nack);
    RUN_TEST(test_bad_addr_unexpected_ack);
    RUN_TEST(test_spi_speed);
    RUN_TEST(test_cam_clk_writes_and_verifies_clkrc);
    RUN_TEST(test_cam_clk_rejects_bad_values);
    RUN_TEST(test_cam_clk_silent_camera);
    RUN_TEST(test_snap_dumps_a_160x120_frame);
    RUN_TEST(test_snap_failure_prints_no_image);
    RUN_TEST(test_cam_exp_prints_exposure_gain_and_product);
    RUN_TEST(test_stats_count_button_presses);
    RUN_TEST(test_stats_without_button);
    RUN_TEST(test_mem);
    RUN_TEST(test_cam_exp_silent_camera);
    RUN_TEST(test_unknown_and_empty);
    RUN_TEST(test_start_prints_prompt);
    RUN_TEST(test_poll_line_editing);
    RUN_TEST(test_poll_ignores_control_bytes_and_overflow);
    RUN_TEST(test_poll_without_input_does_not_wait);
    RUN_TEST(test_poll_runs_one_command_per_pass);
    RUN_TEST(test_product_commands_need_the_application);
    RUN_TEST(test_config_lists_state_and_thresholds);
    RUN_TEST(test_changes_are_applied_and_stored);
    RUN_TEST(test_bad_values_are_rejected);
    RUN_TEST(test_seal_blocks_changes_until_the_right_password);
    RUN_TEST(test_passwords_are_not_echoed);
    RUN_TEST(test_a_flash_failure_is_reported);
    RUN_TEST(test_log_lists_newest_first);
    RUN_TEST(test_dump_prints_the_snapshot_and_checks_it);
    RUN_TEST(test_stats_and_reset);
    RUN_TEST(test_reports_need_the_application_and_a_flash);
    return UNITY_END();
}
