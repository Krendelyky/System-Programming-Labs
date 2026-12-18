#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "cli.h"
#include "fake_board.h"
#include "fake_flash.h"
#include "fake_os.h"
#include "journal_ao.h"
#include "qp_harness.h"
#include "sensor_fixtures.h"
#include "unity.h"

/* LR5: the Journal AO writes the journal; it runs under the harness. */
void setUp(void)
{
    fake_board_reset();
    qp_harness_reset();
    Journal_ctor(app_journal(), app_journal_meter(), NULL);
    qp_harness_start(AO_Journal, 7U, 16U);
}

void tearDown(void) {}

/* LR5: the start-up as the AOs run it on the board: app_init() in main(),
 * then the start-up of I2cBus and of the Journal, then the end of the start
 * (the header and the summary are the Controller's, test_controller.c). */
static void start(void)
{
    app_init();
    selftest_count_t c = { 0U, 0U };
    app_i2c_startup()->run(NULL, &c);
    uint32_t boot = 0U;
    config_t cfg;
    app_journal_startup()->open(NULL, &c, &boot, &cfg);
    const controller_out_t *k = app_controller_out();
    k->started(k->ctx);
}

/* LR5: what the Controller hands over for an event it raised (the hook of
 * app.c), as the Controller AO calls it. */
static void raise(event_type_t type, uint64_t t_us, int32_t value)
{
    const controller_out_t *k = app_controller_out();
    const event_t e = { .type = type, .boot = app_journal()->boot, .t_us = t_us, .value = value };
    k->event(k->ctx, &e);
}

/* Everything App/ needs comes through board.h; no device answers here. The
 * I2C part first, then the flash part with the journal. */
static void test_start_prints_the_selftest_and_the_journal(void)
{
    start();
    const char *out = fake_board_console;
    const char *scan = strstr(out, "[INIT] Scanning I2C sensor bus...\r\n");
    const char *acc = strstr(out, "SELFTEST,lsm303d,FAIL,id=0x00,exp=0x49,err=NACK\r\n");
    const char *flash = strstr(out, "SELFTEST,w25q32,");
    const char *journal = strstr(out, "JOURNAL,");
    TEST_ASSERT_NOT_NULL(scan);
    TEST_ASSERT_NOT_NULL(acc);
    TEST_ASSERT_NOT_NULL(flash);
    TEST_ASSERT_NOT_NULL(journal);
    TEST_ASSERT_TRUE(scan < acc && acc < flash && flash < journal);
    TEST_ASSERT_NULL(strstr(out, "SELFTEST,summary")); /* the Controller's */
}

/* The camera is reset before the first SCCB access. */
static void test_start_resets_camera_first(void)
{
    (void)fixture_bmp180(&fake_board_i2c);
    start();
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
    start();
    const char *tail = "\r\nconsole ready, type help\r\n> ";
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

/* With a flash on the board the boot is counted and events are journalled. */
static void test_events_reach_the_journal(void)
{
    static fake_flash_t chip;
    fake_flash_init(&chip);
    fake_board_flash = &chip.dev;
    start();
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "JOURNAL,OK,boot=1,records=0\r\n"));
    fake_board_camera_fill = 0x5A;
    raise(EVENT_DOOR, 77, 200);
    for (int i = 0; i < 600; i++) {
        app_tick();
        qp_harness_tick(1);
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
    start();
    fake_board_marker.level = 0;
    raise(EVENT_SENSOR_LOST, 1, 0x1D);
    TEST_ASSERT_EQUAL_INT(0, fake_board_marker.level); /* no picture, no pulse */
    app_tick();
    raise(EVENT_SHOCK, 2, 3500);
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
    start();
    raise(EVENT_SHOCK, 1, 3500);
    raise(EVENT_TILT, 2, 70);
    TEST_ASSERT_TRUE(sched_run_group(app_sched(), 8U));
    TEST_ASSERT_EQUAL_INT(1, fake_board_marker.level);
    TEST_ASSERT_TRUE(sched_run_group(app_sched(), 8U));
    TEST_ASSERT_EQUAL_INT(0, fake_board_marker.level);
}

/* The Controller never waits for the picture: it only queues the incident, the
 * camera task takes the picture. */
static void test_the_picture_is_the_camera_tasks(void)
{
    start();
    const size_t captures = fake_board_captures;
    raise(EVENT_SHOCK, 2, 3500);
    TEST_ASSERT_EQUAL(captures, fake_board_captures);
    TEST_ASSERT_TRUE(sched_run_group(app_sched(), 8U)); /* the camera task */
    TEST_ASSERT_EQUAL(captures + 1U, fake_board_captures);
}

/* LR4: more incidents than the camera queue holds are recorded without a
 * picture and counted as limited. */
static void test_full_incident_queue_counts_as_limited(void)
{
    start();
    const uint32_t limited = app_snapshot()->limited;
    for (int i = 0; i < 9; i++) {
        raise(EVENT_SHOCK, (uint64_t)i, 3500);
    }
    TEST_ASSERT_EQUAL(limited + 1U, app_snapshot()->limited);
}

/* Losing a sensor is logged without taking a picture. */
static void test_no_snapshot_for_a_lost_sensor(void)
{
    start();
    raise(EVENT_SENSOR_LOST, 1, 0x1D);
    app_tick();
    TEST_ASSERT_EQUAL(0, fake_board_captures);
}

/* A busy chip ignores the JEDEC ID. LR5: the command goes to the Journal AO,
 * which runs it once the flash step is over. */
static void test_flash_commands_wait_for_the_journal(void)
{
    static fake_flash_t chip;
    fake_flash_init(&chip);
    fake_board_flash = &chip.dev;
    start();
    chip.busy_polls = 50; /* slower than the loop, but only after the boot */
    raise(EVENT_DOOR, 77, 200);
    app_tick();
    app_tick();
    (void)qp_harness_run(); /* the Journal starts the first step */
    TEST_ASSERT_TRUE(app_journal()->in_flight);
    cli_exec("spi_id");
    (void)qp_harness_run();
    TEST_ASSERT_NULL(strstr(fake_board_console, "CAP,w25q32_jedec")); /* waits */
    for (int i = 0; i < 5000 && strstr(fake_board_console, "CAP,w25q32_jedec") == NULL; i++) {
        qp_harness_tick(1);
    }
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "CAP,w25q32_jedec,OK,jedec=EF4016"));
    TEST_ASSERT_EQUAL(0, chip.violations);
}

/* A sealed device with its flash pulled must not become an unsealed one. */
static void test_unreadable_settings_lock_the_device(void)
{
    start(); /* no flash answers */
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "CFG,WARN,settings not read, locked"));
    fake_board_reset();
    cli_exec("disarm");
    cli_exec("mode site");
    cli_exec("config");
    (void)qp_harness_run(); /* LR5: the Journal answers */
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "CFG,FAIL,err=UNAVAILABLE"));
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "mode=cargo,armed=1"));
    TEST_ASSERT_NULL(strstr(fake_board_console, "armed=0"));

    static fake_flash_t chip;
    fake_flash_init(&chip);
    fake_board_flash = &chip.dev; /* plugged back in */
    cli_exec("disarm");
    (void)qp_harness_run();
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "armed=0"));
}

/* B1 is wired at start: the interrupt reports its presses to the Controller AO
 * (the press itself is tested with the AO, test_controller.c). */
static void test_button_is_wired_at_start(void)
{
    TEST_ASSERT_FALSE(fake_board_button_enabled());
    start();
    TEST_ASSERT_TRUE(fake_board_button_enabled());
}

/* LR4: the product runs in the tasks of docs/rtos-design.md, all released at the
 * end of the start (one notification each). LR5: the sensors, the detectors and
 * the button belong to the Imu, Env and Controller AOs (aos.c): no OS task of
 * App/ for them. */
static void test_start_creates_the_tasks(void)
{
    start();
    static const struct {
        const char *name;
        unsigned priority;
    } want[] = {
        { "camera", 1 },
    };
    static const char *const gone[] = { "imu",     "baro",   "recovery", "events", "button",
                                        "console", "logger", "app" };
    for (size_t i = 0; i < sizeof gone / sizeof gone[0]; i++) {
        TEST_ASSERT_NULL_MESSAGE(fake_os_task(gone[i]), gone[i]);
    }
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        const os_task_t t = fake_os_task(want[i].name);
        TEST_ASSERT_NOT_NULL_MESSAGE(t, want[i].name);
        TEST_ASSERT_EQUAL_MESSAGE(want[i].priority, t->priority, want[i].name);
        TEST_ASSERT_EQUAL_MESSAGE(1, t->notified, want[i].name);
    }
}

/* LR4: no super loop is left, so an entry outside every OS task (group 0)
 * would never run on the board. LR5: the rows of the AOs are the exception, the
 * AOs record them themselves (the meters of app.c). */
static bool run_by_an_ao(const char *name)
{
    static const char *const rows[] = { "accel",    "gyro",   "mag",     "i2c_wait", "baro",
                                        "baro_poll", "monitor", "events", "button",
                                        "journal" };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        if (strcmp(rows[i], name) == 0) {
            return true;
        }
    }
    return false;
}

static void test_every_entry_has_an_os_task(void)
{
    start();
    const sched_t *s = app_sched();
    for (size_t i = 0; i < s->count; i++) {
        const bool ao = run_by_an_ao(s->tasks[i].name);
        TEST_ASSERT_EQUAL_MESSAGE(ao, s->tasks[i].group == 0, s->tasks[i].name);
    }
}

/* LR5: what the AOs report lands in the rows of the table. */
static void test_the_meters_feed_the_rows(void)
{
    start();
    sched_t *s = app_sched();
    const imu_meter_t *im = app_imu_meter();
    sched_task_t *accel = sched_find(s, "accel");
    TEST_ASSERT_NOT_NULL(accel);
    im->started(im->ctx, IMU_ACCEL, 1000, 2, true);
    im->spent(im->ctx, IMU_ACCEL, 940);
    TEST_ASSERT_EQUAL_UINT32(2, accel->missed);
    TEST_ASSERT_EQUAL_UINT32(1, accel->runs);
    TEST_ASSERT_EQUAL_UINT32(940, accel->time.max_us);

    const env_meter_t *em = app_env_meter();
    sched_task_t *baro = sched_find(s, "baro");
    em->started(em->ctx, 5000, 0);
    em->spent(em->ctx, ENV_START, 800);
    TEST_ASSERT_EQUAL_UINT32(1, baro->runs);
    TEST_ASSERT_EQUAL_UINT32(800, baro->time.max_us);

    const controller_out_t *k = app_controller_out();
    sched_task_t *monitor = sched_find(s, "monitor");
    sched_task_t *button = sched_find(s, "button");
    k->ran(k->ctx, CONTROLLER_MONITOR, 6000, 120);
    k->ran(k->ctx, CONTROLLER_BUTTON, 7000, 30);
    TEST_ASSERT_EQUAL_UINT32(1, monitor->runs);
    TEST_ASSERT_EQUAL_UINT32(120, monitor->time.max_us);
    TEST_ASSERT_EQUAL_UINT32(1, button->runs);
}

/* LR5: a lost sensor goes to the Journal AO at once, without the camera task
 * and without a picture. */
static void test_a_lost_sensor_goes_to_the_journal(void)
{
    static fake_flash_t chip;
    fake_flash_init(&chip);
    fake_board_flash = &chip.dev;
    start();
    raise(EVENT_SENSOR_LOST, 1, 0x1D);
    qp_harness_tick(200);
    TEST_ASSERT_EQUAL_UINT32(1, journal_count(app_journal()));
    journal_record_t r;
    TEST_ASSERT_EQUAL(BUS_OK, journal_get(app_journal(), 0, &r));
    TEST_ASSERT_EQUAL(EVENT_SENSOR_LOST, r.event.type);
    TEST_ASSERT_EQUAL_UINT32(0, r.image_len);
    TEST_ASSERT_EQUAL(0, fake_board_captures);
    TEST_ASSERT_TRUE(sched_find(app_sched(), "journal")->runs > 0U);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_start_prints_the_selftest_and_the_journal);
    RUN_TEST(test_start_resets_camera_first);
    RUN_TEST(test_start_ends_with_console_prompt);
    RUN_TEST(test_console_line_runs_one_command);
    RUN_TEST(test_events_reach_the_journal);
    RUN_TEST(test_marker_spans_incident_to_snapshot);
    RUN_TEST(test_marker_covers_every_queued_incident);
    RUN_TEST(test_the_picture_is_the_camera_tasks);
    RUN_TEST(test_full_incident_queue_counts_as_limited);
    RUN_TEST(test_no_snapshot_for_a_lost_sensor);
    RUN_TEST(test_flash_commands_wait_for_the_journal);
    RUN_TEST(test_unreadable_settings_lock_the_device);
    RUN_TEST(test_button_is_wired_at_start);
    RUN_TEST(test_start_creates_the_tasks);
    RUN_TEST(test_every_entry_has_an_os_task);
    RUN_TEST(test_a_lost_sensor_goes_to_the_journal);
    RUN_TEST(test_the_meters_feed_the_rows);
    return UNITY_END();
}
