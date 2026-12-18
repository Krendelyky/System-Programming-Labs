#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "cli.h"
#include "fake_board.h"
#include "fake_flash.h"
#include "fake_os.h"
#include "sensor_fixtures.h"
#include "unity.h"

void setUp(void)
{
    fake_board_reset();
}

void tearDown(void) {}

/* Everything App/ needs comes through board.h; no device answers here. */
static void test_start_prints_banner_selftest_and_summary(void)
{
    app_start();
    const char *out = fake_board_console;
    TEST_ASSERT_EQUAL_STRING_LEN("\r\n========================================\r\n"
                                 "hello from STM32 Nucleo-F411RE!\r\n",
                                 out, 77);
    TEST_ASSERT_NOT_NULL(strstr(out, "[INIT] Scanning I2C sensor bus...\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "SELFTEST,lsm303d,FAIL,id=0x00,exp=0x49,err=NACK\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "SELFTEST,summary,FAIL,pass=0,fail=6\r\n"));
}

/* The camera is reset before the first SCCB access. */
static void test_start_resets_camera_first(void)
{
    (void)fixture_bmp180(&fake_board_i2c);
    app_start();
    TEST_ASSERT_EQUAL(2, fake_board_cam_reset.writes);
    TEST_ASSERT_EQUAL(0, fake_board_cam_reset.log[0]);
    TEST_ASSERT_EQUAL(1, fake_board_cam_reset.log[1]);
    TEST_ASSERT_EQUAL(0, fake_board_cam_pwdn.level);
    /* The reset happened at t = 0, before any delay of the self-test. */
    TEST_ASSERT_EQUAL_UINT32(0, fake_board_cam_reset.log_ms[0]);
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "SELFTEST,bmp180,OK"));
}

static void test_start_ends_with_console_prompt(void)
{
    app_start();
    const char *tail = "========================================\r\n"
                       "\r\nconsole ready, type help\r\n> ";
    TEST_ASSERT_EQUAL_STRING(tail, fake_board_console + fake_board_console_len - strlen(tail));
}

/* LR5: a line from the Console AO runs one command, as the "console" entry of
 * the task table. */
static void test_console_line_runs_one_command(void)
{
    app_console_line("uart", false);
    TEST_ASSERT_EQUAL_STRING("uart\r\nCAP,uart,OK,text=UART 0123456789 ABCDEF\r\n> ",
                             fake_board_console);
}

/* A queued event becomes one EVT line in the main loop. */
static void test_tick_logs_queued_events(void)
{
    app_start();
    fake_board_reset();
    TEST_ASSERT_TRUE(events_push(app_events(), EVENT_SHOCK, 12500123, 3500));
    app_tick();
    TEST_ASSERT_NOT_NULL(
        strstr(fake_board_console, "EVT t_us=12500123 name=shock boot=0 value=3500\r\n"));
}

/* With a flash on the board the boot is counted and events are journalled. */
static void test_events_reach_the_journal(void)
{
    static fake_flash_t chip;
    fake_flash_init(&chip);
    fake_board_flash = &chip.dev;
    app_start();
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "JOURNAL,OK,boot=1,records=0\r\n"));
    fake_board_camera_fill = 0x5A;
    TEST_ASSERT_TRUE(events_push(app_events(), EVENT_DOOR, 77, 200));
    for (int i = 0; i < 600; i++) {
        app_tick();
        fake_board_clock.now_ms++;
    }
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "name=capture_done"));
    TEST_ASSERT_EQUAL_UINT32(1, journal_count(app_journal()));
    journal_record_t r;
    TEST_ASSERT_EQUAL(BUS_OK, journal_get(app_journal(), 0, &r));
    TEST_ASSERT_EQUAL(EVENT_DOOR, r.event.type);
    TEST_ASSERT_EQUAL_UINT32(1, r.event.boot);
    TEST_ASSERT_EQUAL_UINT32(SNAPSHOT_SIZE, r.image_len);
    uint8_t pixel = 0;
    TEST_ASSERT_EQUAL(BUS_OK, journal_read_image(app_journal(), &r, SNAPSHOT_SIZE - 1U, &pixel, 1));
    TEST_ASSERT_EQUAL_HEX8(0x5A, pixel);
}

/* FR-09 on the analyzer: DBG_MARKER rises with the incident, falls after the picture. */
static void test_marker_spans_incident_to_snapshot(void)
{
    app_start();
    fake_board_marker.level = 0;
    TEST_ASSERT_TRUE(events_push(app_events(), EVENT_SENSOR_LOST, 1, 0x1D));
    TEST_ASSERT_EQUAL_INT(0, fake_board_marker.level); /* no picture, no pulse */
    app_tick();
    TEST_ASSERT_TRUE(events_push(app_events(), EVENT_SHOCK, 2, 3500));
    TEST_ASSERT_EQUAL_INT(1, fake_board_marker.level);
    const size_t captures = fake_board_captures;
    for (int i = 0; i < 5 && fake_board_captures == captures; i++) {
        app_tick();
    }
    TEST_ASSERT_EQUAL(captures + 1U, fake_board_captures);
    TEST_ASSERT_EQUAL_INT(0, fake_board_marker.level);
}

/* LR4: two incidents in the camera queue keep one pulse until the second
 * picture is settled (here refused by the 3 s rate limit). */
static void test_marker_covers_every_queued_incident(void)
{
    app_start();
    TEST_ASSERT_TRUE(events_push(app_events(), EVENT_SHOCK, 1, 3500));
    TEST_ASSERT_TRUE(events_push(app_events(), EVENT_TILT, 2, 70));
    TEST_ASSERT_TRUE(sched_run_group(app_sched(), 3U));
    TEST_ASSERT_TRUE(sched_run_group(app_sched(), 3U));
    TEST_ASSERT_TRUE(sched_run_group(app_sched(), 8U));
    TEST_ASSERT_EQUAL_INT(1, fake_board_marker.level);
    TEST_ASSERT_TRUE(sched_run_group(app_sched(), 8U));
    TEST_ASSERT_EQUAL_INT(0, fake_board_marker.level);
}

/* LR4: the EVT line does not wait for the picture; the camera task takes it. */
static void test_incident_line_comes_before_the_picture(void)
{
    app_start();
    const size_t captures = fake_board_captures;
    TEST_ASSERT_TRUE(events_push(app_events(), EVENT_SHOCK, 2, 3500));
    memset(fake_board_console, 0, sizeof fake_board_console);
    fake_board_console_len = 0;
    TEST_ASSERT_TRUE(sched_run_group(app_sched(), 3U)); /* the events task alone */
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "name=shock"));
    TEST_ASSERT_EQUAL(captures, fake_board_captures);
    TEST_ASSERT_TRUE(sched_run_group(app_sched(), 8U)); /* the camera task */
    TEST_ASSERT_EQUAL(captures + 1U, fake_board_captures);
}

/* LR4: more incidents than the camera queue holds are recorded without a
 * picture and counted as limited. */
static void test_full_incident_queue_counts_as_limited(void)
{
    app_start();
    const uint32_t limited = app_snapshot()->limited;
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT_TRUE(events_push(app_events(), EVENT_SHOCK, (uint64_t)i, 3500));
        TEST_ASSERT_TRUE(sched_run_group(app_sched(), 3U));
    }
    TEST_ASSERT_EQUAL(limited + 1U, app_snapshot()->limited);
}

/* Losing a sensor is logged without taking a picture. */
static void test_no_snapshot_for_a_lost_sensor(void)
{
    app_start();
    TEST_ASSERT_TRUE(events_push(app_events(), EVENT_SENSOR_LOST, 1, 0x1D));
    app_tick();
    TEST_ASSERT_EQUAL(0, fake_board_captures);
}

/* A busy chip ignores the JEDEC ID: the console waits for the journal. */
static void test_flash_commands_wait_for_the_journal(void)
{
    static fake_flash_t chip;
    fake_flash_init(&chip);
    fake_board_flash = &chip.dev;
    app_start();
    chip.busy_polls = 50; /* slower than the loop, but only after the boot */
    TEST_ASSERT_TRUE(events_push(app_events(), EVENT_DOOR, 77, 200));
    app_tick();
    app_tick();
    TEST_ASSERT_TRUE(app_journal()->in_flight);
    cli_exec("spi_id");
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "CAP,w25q32_jedec,OK,jedec=EF4016"));
    TEST_ASSERT_EQUAL(0, chip.violations);
}

/* A sealed device with its flash pulled must not become an unsealed one. */
static void test_unreadable_settings_lock_the_device(void)
{
    app_start(); /* no flash answers */
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "CFG,WARN,settings not read, locked"));
    fake_board_reset();
    cli_exec("disarm");
    cli_exec("mode site");
    cli_exec("config");
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "CFG,FAIL,err=UNAVAILABLE"));
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "mode=cargo,armed=1"));
    TEST_ASSERT_NULL(strstr(fake_board_console, "armed=0"));

    static fake_flash_t chip;
    fake_flash_init(&chip);
    fake_board_flash = &chip.dev; /* plugged back in */
    cli_exec("disarm");
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "armed=0"));
}

static void clear_console(void)
{
    fake_board_console_len = 0;
    fake_board_console[0] = '\0';
}

/* B1 is wired at start; a press becomes one EVT line with its waiting time. */
static void test_button_press_is_logged_with_latency(void)
{
    TEST_ASSERT_FALSE(fake_board_button_enabled());
    app_start();
    TEST_ASSERT_TRUE(fake_board_button_enabled());
    fake_board_clock.now_ms = 2000;   /* the loop gets to it at 2.000 s */
    fake_board_button(1987654, true); /* pressed 12.346 ms earlier */
    clear_console();
    app_tick();
    /* Tasks before it in the pass may let fake time run on: at least 12.346 ms. */
    const char *prefix = "EVT t_us=1987654 name=button boot=0 value=";
    const char *evt = strstr(fake_board_console, prefix);
    TEST_ASSERT_NOT_NULL(evt);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(12346, strtoul(evt + strlen(prefix), NULL, 10));
    TEST_ASSERT_EQUAL_UINT32(1, app_button()->handled);
    /* LR4: the interrupt woke the button task (after the start notification). */
    TEST_ASSERT_EQUAL(2, fake_os_task("button")->notified);
    /* Nothing pressed since: no more lines from the button. */
    clear_console();
    app_tick();
    TEST_ASSERT_NULL(strstr(fake_board_console, "name=button"));
}

/* LR4: the product runs in the tasks of docs/rtos-design.md, all released at the
 * end of the start (one notification each). LR5: imu is the Imu AO now
 * (App/imu.c, started in App/aos.c), no OS task of App/; baro and recovery are the
 * Env AO (App/env.c). */
static void test_start_creates_the_tasks(void)
{
    app_run(); /* LR4: only the start, then the OS tasks run the product */
    static const struct {
        const char *name;
        unsigned priority;
    } want[] = {
        { "events", 3 }, { "logger", 2 }, { "button", 5 }, { "camera", 1 },
    };
    TEST_ASSERT_NULL(fake_os_task("imu"));
    TEST_ASSERT_NULL(fake_os_task("baro"));
    TEST_ASSERT_NULL(fake_os_task("recovery"));
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        const os_task_t t = fake_os_task(want[i].name);
        TEST_ASSERT_NOT_NULL_MESSAGE(t, want[i].name);
        TEST_ASSERT_EQUAL_MESSAGE(want[i].priority, t->priority, want[i].name);
        TEST_ASSERT_EQUAL_MESSAGE(1, t->notified, want[i].name);
    }
    /* LR5: the console is the Console AO (aos.c), no task of the product. */
    TEST_ASSERT_NULL(fake_os_task("console"));
}

/* LR4: no super loop is left, so an entry outside every OS task (group 0)
 * would never run on the board. LR5: the rows of the Imu and Env AOs are the
 * exception, they record them themselves (app_imu_sink, app_env_sink). */
static bool run_by_aos(const char *name)
{
    static const char *const rows[] = { "accel", "gyro", "mag", "i2c_wait", "baro",
                                        "baro_poll" };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        if (strcmp(rows[i], name) == 0) {
            return true;
        }
    }
    return false;
}

static void test_every_entry_has_an_os_task(void)
{
    app_start();
    const sched_t *s = app_sched();
    for (size_t i = 0; i < s->count; i++) {
        const bool aos = run_by_aos(s->tasks[i].name);
        TEST_ASSERT_EQUAL_MESSAGE(aos, s->tasks[i].group == 0, s->tasks[i].name);
    }
}

/* LR5: what Imu reports lands where the LR4 rows and detectors expect it. */
static void test_imu_sink_feeds_the_lr4_rows(void)
{
    app_start();
    const imu_sink_t *k = app_imu_sink();
    sched_t *s = app_sched();
    sched_task_t *accel = sched_find(s, "accel");
    TEST_ASSERT_NOT_NULL(accel);
    k->started(k->ctx, IMU_ACCEL, 1000, 2, true);
    k->spent(k->ctx, IMU_ACCEL, 940);
    TEST_ASSERT_EQUAL_UINT32(2, accel->missed);
    TEST_ASSERT_EQUAL_UINT32(1, accel->runs);
    TEST_ASSERT_EQUAL_UINT32(940, accel->time.max_us);
    const uint32_t count = app_sensors()->accel_count;
    const vec3_t v = { 1, 2, 1000 };
    k->sample(k->ctx, IMU_ACCEL, &v);
    k->sample(k->ctx, IMU_GYRO, &v);
    k->sample(k->ctx, IMU_MAG, &v);
    k->sample(k->ctx, IMU_BUS_WAIT, &v); /* not a sample: ignored */
    TEST_ASSERT_EQUAL_UINT32(count + 1U, app_sensors()->accel_count);
    TEST_ASSERT_EQUAL_INT32(1000, app_sensors()->rate_mdps.z);
    TEST_ASSERT_EQUAL_INT32(1000, app_sensors()->mag_mgauss.z);
    k->cycle(k->ctx); /* the detectors run */
    k->sensor(k->ctx, BOARD_ADDR_LSM303D, true);
    k->sensor(k->ctx, BOARD_ADDR_LSM303D, false);
    TEST_ASSERT_EQUAL_size_t(2, events_pending(app_events()));
}

/* LR5: what Env reports lands in the barometer rows and the detectors' data. */
static void test_env_sink_feeds_the_lr4_rows(void)
{
    app_start();
    const env_sink_t *k = app_env_sink();
    sched_t *s = app_sched();
    sched_task_t *baro = sched_find(s, "baro");
    sched_task_t *poll = sched_find(s, "baro_poll");
    sched_task_t *wait = sched_find(s, "i2c_wait");
    TEST_ASSERT_NOT_NULL(baro);
    TEST_ASSERT_NOT_NULL(poll);
    k->started(k->ctx, 5000, 1);
    k->spent(k->ctx, ENV_START, 300);
    k->spent(k->ctx, ENV_COLLECT, 900);
    k->spent(k->ctx, ENV_BUS_WAIT, 1200);
    TEST_ASSERT_EQUAL_UINT32(1, baro->missed);
    TEST_ASSERT_EQUAL_UINT32(300, baro->time.max_us);
    TEST_ASSERT_EQUAL_UINT32(900, poll->time.max_us);
    TEST_ASSERT_EQUAL_UINT32(1200, wait->time.max_us);
    const bmp180_data_t air = { .temperature_dc = 215, .pressure_pa = 100100 };
    const uint32_t count = app_sensors()->air_count;
    k->sample(k->ctx, &air);
    TEST_ASSERT_EQUAL_UINT32(count + 1U, app_sensors()->air_count);
    TEST_ASSERT_EQUAL_INT32(215, app_sensors()->air.temperature_dc);
    k->sensor(k->ctx, BOARD_ADDR_BMP180, true);
    k->sensor(k->ctx, BOARD_ADDR_BMP180, false);
    TEST_ASSERT_EQUAL_size_t(2, events_pending(app_events()));
}

/* LR4: a queued record wakes the journal writer. */
static void test_event_wakes_the_logger(void)
{
    static fake_flash_t chip;
    fake_flash_init(&chip);
    fake_board_flash = &chip.dev;
    app_start();
    const os_task_t logger = fake_os_task("logger");
    TEST_ASSERT_TRUE(events_push(app_events(), EVENT_SENSOR_LOST, 1, 0x1D));
    app_tick();
    TEST_ASSERT_EQUAL(2, logger->notified); /* the start, then the record */
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_start_prints_banner_selftest_and_summary);
    RUN_TEST(test_start_resets_camera_first);
    RUN_TEST(test_start_ends_with_console_prompt);
    RUN_TEST(test_console_line_runs_one_command);
    RUN_TEST(test_tick_logs_queued_events);
    RUN_TEST(test_events_reach_the_journal);
    RUN_TEST(test_marker_spans_incident_to_snapshot);
    RUN_TEST(test_marker_covers_every_queued_incident);
    RUN_TEST(test_incident_line_comes_before_the_picture);
    RUN_TEST(test_full_incident_queue_counts_as_limited);
    RUN_TEST(test_no_snapshot_for_a_lost_sensor);
    RUN_TEST(test_flash_commands_wait_for_the_journal);
    RUN_TEST(test_unreadable_settings_lock_the_device);
    RUN_TEST(test_button_press_is_logged_with_latency);
    RUN_TEST(test_start_creates_the_tasks);
    RUN_TEST(test_every_entry_has_an_os_task);
    RUN_TEST(test_event_wakes_the_logger);
    RUN_TEST(test_imu_sink_feeds_the_lr4_rows);
    RUN_TEST(test_env_sink_feeds_the_lr4_rows);
    return UNITY_END();
}
