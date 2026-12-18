/*
 * Camera AO (LR5) with I2cBus and the Journal on the fakes: the light once a
 * second, the picture of an incident started by the VSYNC interrupt, the 3 s
 * limit, a missing frame, a frame met too late and a busy frame buffer.
 */
#include <string.h>

#include "camera.h"
#include "console.h"
#include "fake_board.h"
#include "fake_flash.h"
#include "i2c_bus.h"
#include "journal_ao.h"
#include "marker.h"
#include "qp_harness.h"
#include "qp_spy.h"
#include "signals.h"
#include "unity.h"

static snapshot_t snap;
static fake_flash_t chip;
static journal_t j;
static unsigned ran_count[CAMERA_KIND_COUNT];

static void ran(void *ctx, camera_kind_t kind, uint64_t start_us, uint32_t spent_us)
{
    (void)ctx;
    (void)start_us;
    (void)spent_us;
    ran_count[kind]++;
}

static const camera_meter_t meter = { ran, NULL };

static void journal_ran(void *ctx, uint64_t start_us, uint32_t spent_us)
{
    (void)ctx;
    (void)start_us;
    (void)spent_us;
}

static const journal_meter_t journal_meter = { journal_ran, NULL };

/* The Console runs too (LR5 step 8): it gets the frame of snap. */
static SnapDoneEvt snap_reply;
static unsigned snap_replies;

static void console_started(void) {}

static void console_line(const char *text, bool too_long)
{
    (void)text;
    (void)too_long;
}

static void console_event(QEvt const *e)
{
    snap_reply = *(const SnapDoneEvt *)e;
    snap_replies++;
    if (snap_reply.frame != NULL) {
        camera_snap_done(); /* "printed" */
    }
}

static const console_hooks_t console_hooks = { console_started, console_line, console_event };

void setUp(void)
{
    fake_board_reset();
    qp_harness_reset();
    marker_init();
    snapshot_init(&snap);
    memset(ran_count, 0, sizeof ran_count);
    fake_flash_init(&chip);
    TEST_ASSERT_EQUAL(BUS_OK, journal_init(&j, &chip.dev, board_clock()));
    I2cBus_ctor(&fake_board_i2c.bus, NULL);
    qp_harness_start(AO_I2cBus, 9U, 8U);
    Journal_ctor(&j, &journal_meter, NULL);
    qp_harness_start(AO_Journal, 7U, 16U);
    Camera_ctor(AO_I2cBus, &snap, &meter);
    qp_harness_start(AO_Camera, 2U, 8U);
    Console_ctor();
    qp_harness_start(AO_Console, 3U, 16U);
    console_start(&console_hooks);
    snap_replies = 0;
    qp_spy_start(1U);
    (void)qp_harness_run();
}

void tearDown(void) {}

static void start(void)
{
    static const QEvt go = QEVT_INITIALIZER(CAMERA_START_SIG);
    QACTIVE_POST(AO_Camera, &go, (void *)0);
    (void)qp_harness_run();
}

/* An incident as the Controller raises it: the marker goes up with it. */
static void incident(event_type_t type)
{
    if (event_is_incident(type)) {
        marker_hold();
    }
    IncidentEvt *i = Q_NEW(IncidentEvt, INCIDENT_SIG);
    i->event = (event_t){ .type = type, .boot = j.boot, .t_us = 1000U, .value = 1 };
    QACTIVE_PUBLISH(&i->super, (void *)0);
    (void)qp_harness_run();
}

static void frame(void)
{
    TEST_ASSERT_TRUE(fake_board_frame_start());
    (void)qp_harness_run();
}

/* Until the journal rests. */
static void settle(void)
{
    for (int i = 0; i < 5000 && !journal_idle(&j); i++) {
        qp_harness_tick(1);
    }
    qp_harness_tick(5);
}

static void test_nothing_before_the_start(void)
{
    qp_harness_tick(2500);
    TEST_ASSERT_EQUAL_size_t(0, fake_board_i2c.count);
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.light);
}

/* FR-08: the exposure once a second through I2cBus, published as LIGHT_SAMPLE. */
static void test_the_light_once_a_second(void)
{
    fake_i2c_device_t *cam = fake_i2c_add(&fake_board_i2c, BOARD_ADDR_OV7670);
    cam->regs[0x10] = 0x40; /* AECH */
    start();
    qp_harness_tick(3000);
    TEST_ASSERT_EQUAL_UINT32(3, qp_spy.light);
    TEST_ASSERT_TRUE(qp_spy.last_light.darkness > 0U);
    TEST_ASSERT_EQUAL_UINT(3, ran_count[CAMERA_LIGHT]);
}

/* FR-09: an incident waits for the next frame start, the frame is read and
 * written with the record; the buffer comes back with STORE_DONE. */
static void test_an_incident_gets_its_picture(void)
{
    fake_board_camera_fill = 0x5A;
    start();
    incident(EVENT_SHOCK);
    TEST_ASSERT_TRUE(fake_board_frame_waiting);
    TEST_ASSERT_EQUAL_UINT32(1, marker_holds()); /* until the picture is taken */
    frame();
    TEST_ASSERT_EQUAL_UINT32(1, snap.taken);
    TEST_ASSERT_EQUAL_UINT32(0, marker_holds());
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "name=capture_done"));
    settle();
    journal_record_t r;
    TEST_ASSERT_EQUAL(BUS_OK, journal_get(&j, 0, &r));
    TEST_ASSERT_EQUAL(EVENT_SHOCK, r.event.type);
    TEST_ASSERT_EQUAL_UINT32(SNAPSHOT_SIZE, r.image_len);
    uint8_t px = 0;
    TEST_ASSERT_EQUAL(BUS_OK, journal_read_image(&j, &r, 100, &px, 1));
    TEST_ASSERT_EQUAL_HEX8(0x5A, px);
    TEST_ASSERT_EQUAL_UINT(1, ran_count[CAMERA_SNAPSHOT]);

    qp_harness_tick(3000); /* the buffer is back, 3 s passed: the next one */
    incident(EVENT_TILT);
    TEST_ASSERT_TRUE(fake_board_frame_waiting);
}

/* At most one picture in 3 s: the next incident is recorded without one. */
static void test_the_rate_limit_records_without_a_picture(void)
{
    start();
    incident(EVENT_SHOCK);
    frame();
    settle();
    incident(EVENT_TILT); /* well within 3 s */
    TEST_ASSERT_FALSE(fake_board_frame_waiting);
    TEST_ASSERT_EQUAL_UINT32(1, snap.limited);
    TEST_ASSERT_EQUAL_UINT32(0, marker_holds());
    settle();
    TEST_ASSERT_EQUAL_UINT32(2, j.written);
    journal_record_t r;
    TEST_ASSERT_EQUAL(BUS_OK, journal_get(&j, 0, &r));
    TEST_ASSERT_EQUAL(EVENT_TILT, r.event.type);
    TEST_ASSERT_EQUAL_UINT32(0, r.image_len);
}

/* No frame start within a second: the picture failed, the record goes alone. */
static void test_no_frame_is_a_failed_picture(void)
{
    start();
    incident(EVENT_DOOR);
    qp_harness_tick(CAMERA_FRAME_WAIT_MS);
    TEST_ASSERT_FALSE(fake_board_frame_waiting);
    TEST_ASSERT_EQUAL_UINT32(1, snap.failed);
    TEST_ASSERT_EQUAL_UINT32(0, marker_holds());
    settle();
    TEST_ASSERT_EQUAL_UINT32(1, j.written);
}

/* The Camera got the CPU after the first lines: it waits for the next frame
 * rather than storing a cut one. A bad frame is a failed picture. */
static void test_a_late_or_bad_frame(void)
{
    start();
    incident(EVENT_SHOCK);
    fake_board_frame_status = BUS_ERR_BUSY;
    frame();
    TEST_ASSERT_TRUE(fake_board_frame_waiting);
    TEST_ASSERT_EQUAL_UINT32(0, snap.taken);
    fake_board_camera_status = BUS_ERR_DATA;
    frame();
    TEST_ASSERT_EQUAL_UINT32(1, snap.failed);
    TEST_ASSERT_EQUAL_UINT32(0, marker_holds());
}

/* While the Journal writes the frame, an incident is recorded without a
 * picture (snap_busy). A sensor lost is no incident: not the Camera's. */
static void test_a_busy_buffer_and_a_lost_sensor(void)
{
    chip.busy_polls = 50; /* slow flash: the frame stays in the journal */
    start();
    incident(EVENT_SHOCK);
    frame();
    qp_harness_tick(3100);
    incident(EVENT_TILT);
    TEST_ASSERT_EQUAL_UINT32(1, snap.busy);
    incident(EVENT_SENSOR_LOST);
    TEST_ASSERT_EQUAL_UINT32(1, snap.busy);
    TEST_ASSERT_FALSE(fake_board_frame_waiting);
    TEST_ASSERT_EQUAL_UINT32(0, marker_holds());
}

/* LR5 step 8: snap takes the next frame without a record and lends the buffer
 * to the Console; once it is back, incidents get their pictures again. */
static void test_snap_lends_the_frame_to_the_console(void)
{
    fake_board_camera_fill = 0x33;
    start();
    TEST_ASSERT_TRUE(camera_snap());
    (void)qp_harness_run();
    TEST_ASSERT_TRUE(fake_board_frame_waiting);
    frame();
    TEST_ASSERT_EQUAL_UINT(1, snap_replies);
    TEST_ASSERT_EQUAL(BUS_OK, snap_reply.status);
    TEST_ASSERT_EQUAL_PTR(snap.frame, snap_reply.frame);
    TEST_ASSERT_EQUAL_HEX8(0x33, snap.frame[0]);
    TEST_ASSERT_EQUAL_UINT32(0, snap.taken); /* not an incident picture */
    TEST_ASSERT_EQUAL_UINT(0, ran_count[CAMERA_SNAPSHOT]);

    incident(EVENT_SHOCK); /* the buffer is back: a picture again */
    TEST_ASSERT_TRUE(fake_board_frame_waiting);
}

static void test_snap_without_a_frame_times_out(void)
{
    start();
    TEST_ASSERT_TRUE(camera_snap());
    (void)qp_harness_run();
    qp_harness_tick(CAMERA_FRAME_WAIT_MS + 1U);
    TEST_ASSERT_EQUAL_UINT(1, snap_replies);
    TEST_ASSERT_EQUAL(BUS_ERR_TIMEOUT, snap_reply.status);
    TEST_ASSERT_NULL(snap_reply.frame);
    TEST_ASSERT_EQUAL_UINT32(0, snap.failed);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nothing_before_the_start);
    RUN_TEST(test_the_light_once_a_second);
    RUN_TEST(test_an_incident_gets_its_picture);
    RUN_TEST(test_the_rate_limit_records_without_a_picture);
    RUN_TEST(test_no_frame_is_a_failed_picture);
    RUN_TEST(test_a_late_or_bad_frame);
    RUN_TEST(test_a_busy_buffer_and_a_lost_sensor);
    RUN_TEST(test_snap_lends_the_frame_to_the_console);
    RUN_TEST(test_snap_without_a_frame_times_out);
    return UNITY_END();
}
