/*
 * Controller AO (LR5) on the host: its states, the detectors that run on the
 * published samples, the settings that arrive as events and the B1 press that
 * the fake interrupt posts. The EVT lines go to the fake console (the Console AO
 * does not run here, console_print() writes to the board directly).
 */
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "controller.h"
#include "fake_board.h"
#include "marker.h"
#include "qp_harness.h"
#include "qp_spy.h"
#include "signals.h"
#include "unity.h"

#define CONTROLLER_TEST_PRIO 6U
#define BOOT                 3U

static button_t button;

/* What the Controller reported to the product. */
static struct {
    uint32_t ran[CONTROLLER_KIND_COUNT];
} seen;

static void ran(void *ctx, controller_kind_t kind, uint64_t start_us, uint32_t spent_us)
{
    (void)ctx;
    (void)start_us;
    (void)spent_us;
    seen.ran[kind]++;
}

static const controller_out_t out = { ran, NULL, NULL };

static config_t cfg;

void setUp(void)
{
    fake_board_reset();
    qp_harness_reset();
    memset(&seen, 0, sizeof seen);
    marker_init();
    button_init(&button);
    cfg = config_default();
    Controller_ctor(&button, &out);
    qp_harness_start(AO_Controller, CONTROLLER_TEST_PRIO, 16U);
    qp_spy_start(1U); /* the INCIDENTs it publishes */
    board_button_to(AO_Controller, BUTTON_SIG);
    board_button_on_edge(button_edge, &button);
}

void tearDown(void) {}

/* The READY events of the start-up, as I2cBus and the Journal send them (they
 * do not run here). */
static void ready(QSignal sig, uint16_t pass, uint16_t fail)
{
    ReadyEvt *r = Q_NEW(ReadyEvt, sig);
    r->pass = pass;
    r->fail = fail;
    r->boot = BOOT;
    r->cfg = cfg;
    QACTIVE_POST(AO_Controller, &r->super, (void *)0);
    (void)qp_harness_run();
}

static void run_start(void)
{
    ready(I2C_READY_SIG, 9U, 0U);
    ready(JOURNAL_READY_SIG, 1U, 0U);
}

static void run_config(bool restart)
{
    controller_config(&cfg, restart);
    (void)qp_harness_run();
}

/* An IMU_SAMPLE as Imu publishes it; z in mg of the accelerometer. */
static void imu_accel(int32_t z_mg)
{
    ImuSampleEvt *e = Q_NEW(ImuSampleEvt, IMU_SAMPLE_SIG);
    memset(&e->accel_mg, 0, sizeof e->accel_mg + sizeof e->rate_mdps + sizeof e->mag_mgauss);
    e->t_us = 0;
    e->accel_mg.z = z_mg;
    e->have = IMU_HAS_ACCEL;
    QACTIVE_PUBLISH(&e->super, (void *)0);
    (void)qp_harness_run();
}

static void sensor(QSignal sig, uint8_t addr7)
{
    SensorEvt *e = Q_NEW(SensorEvt, sig);
    e->t_us = 5000U;
    e->addr7 = addr7;
    QACTIVE_PUBLISH(&e->super, (void *)0);
    (void)qp_harness_run();
}

static void clear_console(void)
{
    fake_board_console_len = 0;
    fake_board_console[0] = '\0';
}

/* The start-up is not over: samples and presses are ignored, as in LR4 where
 * the B1 handler was registered at the end of the start. */
static void test_ignores_everything_while_starting(void)
{
    TEST_ASSERT_EQUAL(CONTROLLER_STARTING, controller_state());
    imu_accel(3500);
    sensor(SENSOR_LOST_SIG, 0x1D);
    fake_board_button(1000000, true);
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.incidents);
    TEST_ASSERT_EQUAL_STRING("", fake_board_console);
    TEST_ASSERT_EQUAL(CONTROLLER_STARTING, controller_state());
}

/* The settings pick the state the start leaves to. */
static void test_the_settings_pick_the_state_at_the_start(void)
{
    run_start();
    TEST_ASSERT_EQUAL(CONTROLLER_CARGO, controller_state());

    qp_harness_reset();
    Controller_ctor(&button, &out);
    qp_harness_start(AO_Controller, CONTROLLER_TEST_PRIO, 16U);
    cfg.mode = MODE_SITE;
    run_start();
    TEST_ASSERT_EQUAL(CONTROLLER_SITE, controller_state());

    qp_harness_reset();
    Controller_ctor(&button, &out);
    qp_harness_start(AO_Controller, CONTROLLER_TEST_PRIO, 16U);
    cfg.armed = false;
    run_start();
    TEST_ASSERT_EQUAL(CONTROLLER_DISARMED, controller_state());
}

/* A shock in the samples of cargo mode: one EVT line when the peak ends, then
 * the product. */
static void test_a_shock_is_one_line_and_one_event(void)
{
    run_start();
    clear_console();
    imu_accel(1000); /* 1 g: nothing */
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.incidents);
    fake_board_clock.now_ms = 10;
    imu_accel(3500);
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.incidents); /* the peak is reported when it ends */
    fake_board_clock.now_ms = 12;
    imu_accel(1000);
    TEST_ASSERT_EQUAL_UINT32(1, qp_spy.incidents);
    TEST_ASSERT_EQUAL(EVENT_SHOCK, qp_spy.last_incident.event.type);
    TEST_ASSERT_EQUAL_UINT32(BOOT, qp_spy.last_incident.event.boot);
    TEST_ASSERT_EQUAL_INT32(3500, qp_spy.last_incident.event.value);
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "EVT t_us=12000 name=shock boot=3 value=3500\r\n"));
    TEST_ASSERT_TRUE(seen.ran[CONTROLLER_MONITOR] > 0U);
    TEST_ASSERT_EQUAL_UINT32(1, seen.ran[CONTROLLER_EVENTS]);
}

/* Disarmed: the readings are dropped, nothing is detected. */
static void test_disarmed_detects_nothing(void)
{
    cfg.armed = false;
    run_start();
    imu_accel(3500);
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.incidents);
    TEST_ASSERT_EQUAL_UINT32(0, seen.ran[CONTROLLER_MONITOR]);
}

/* Arming, disarming and the mode move the machine; every restart empties the
 * detectors (a shock peak held before is forgotten). */
static void test_settings_move_the_machine(void)
{
    run_start();
    cfg.armed = false;
    run_config(true);
    TEST_ASSERT_EQUAL(CONTROLLER_DISARMED, controller_state());
    cfg.armed = true;
    cfg.mode = MODE_SITE;
    run_config(true);
    TEST_ASSERT_EQUAL(CONTROLLER_SITE, controller_state());
    cfg.mode = MODE_CARGO;
    run_config(true);
    TEST_ASSERT_EQUAL(CONTROLLER_CARGO, controller_state());
}

/* A threshold changed without restart is used by the next sample. */
static void test_a_threshold_applies_without_a_restart(void)
{
    run_start();
    cfg.shock_mg = 5000;
    run_config(false);
    TEST_ASSERT_EQUAL(CONTROLLER_CARGO, controller_state());
    fake_board_clock.now_ms = 5;
    imu_accel(3500);
    imu_accel(1000);
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.incidents);
    cfg.shock_mg = 3000;
    run_config(false);
    fake_board_clock.now_ms = 6000;
    imu_accel(3500);
    imu_accel(1000);
    TEST_ASSERT_EQUAL_UINT32(1, qp_spy.incidents);
}

/* A loss and a return are events in every state, even disarmed (as in LR4). */
static void test_sensor_loss_and_return_are_events(void)
{
    cfg.armed = false;
    run_start();
    clear_console();
    sensor(SENSOR_LOST_SIG, 0x1D);
    TEST_ASSERT_EQUAL(EVENT_SENSOR_LOST, qp_spy.last_incident.event.type);
    TEST_ASSERT_EQUAL_INT32(0x1D, qp_spy.last_incident.event.value);
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "EVT t_us=5000 name=sensor_lost boot=3 value=29\r\n"));
    sensor(SENSOR_BACK_SIG, 0x1D);
    TEST_ASSERT_EQUAL(EVENT_SENSOR_BACK, qp_spy.last_incident.event.type);
    TEST_ASSERT_EQUAL_UINT32(2, qp_spy.incidents);
}

/* B1: the interrupt posts the press, one EVT line says how long it waited. */
static void test_a_press_is_one_line_with_its_waiting_time(void)
{
    run_start();
    clear_console();
    fake_board_clock.now_ms = 2000; /* the Controller gets to it at 2.000 s */
    fake_board_button(1987654, true);
    (void)qp_harness_run();
    const char *prefix = "EVT t_us=1987654 name=button boot=3 value=";
    const char *line = strstr(fake_board_console, prefix);
    TEST_ASSERT_NOT_NULL(line);
    TEST_ASSERT_EQUAL_UINT32(12346, strtoul(line + strlen(prefix), NULL, 10));
    TEST_ASSERT_EQUAL_UINT32(1, button.handled);
    TEST_ASSERT_EQUAL_UINT32(12346, button.latency_max_us);
    TEST_ASSERT_EQUAL_UINT32(1, seen.ran[CONTROLLER_BUTTON]);
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.incidents); /* a press is no incident */
    /* t1 of the reaction metric: DBG_MARKER rose and fell inside the step. */
    TEST_ASSERT_EQUAL_size_t(2, fake_board_marker.writes - 1U); /* marker_init() wrote once */
    TEST_ASSERT_EQUAL_INT(0, fake_board_marker.level);
    /* The release and a bounce make no line. */
    clear_console();
    fake_board_button(2100000, false);
    fake_board_button(2100500, true);
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_STRING("", fake_board_console);
}

/* The button works in every running state. */
static void test_a_press_is_handled_disarmed_too(void)
{
    cfg.armed = false;
    run_start();
    fake_board_clock.now_ms = 10;
    fake_board_button(9000, true);
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT32(1, button.handled);
}

/* A LIGHT_SAMPLE as the Camera publishes it. */
static void light(uint32_t darkness)
{
    LightSampleEvt *e = Q_NEW(LightSampleEvt, LIGHT_SAMPLE_SIG);
    e->t_us = 0U;
    e->darkness = darkness;
    QACTIVE_PUBLISH(&e->super, (void *)0);
}

/* FR-08 in site mode: the brightness the Camera reports. */
static void test_light_is_detected_in_site_mode(void)
{
    cfg.mode = MODE_SITE;
    run_start();
    for (int i = 0; i < 3; i++) {
        light(252000U); /* the dark room: the reference */
        (void)qp_harness_run();
    }
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.incidents);
    for (int i = 0; i < 3; i++) {
        light(60000U); /* the light is on */
        (void)qp_harness_run();
    }
    TEST_ASSERT_EQUAL_UINT32(1, qp_spy.incidents);
    TEST_ASSERT_EQUAL(EVENT_LIGHT, qp_spy.last_incident.event.type);
}

/* FR-05 in cargo mode: the temperature that stays out of the corridor. */
static void test_a_warm_cargo_is_an_event_after_the_hold_time(void)
{
    run_start();
    EnvSampleEvt *e = Q_NEW(EnvSampleEvt, ENV_SAMPLE_SIG);
    e->t_us = 0;
    e->air.temperature_dc = 300; /* 30 degC against 2..8 */
    e->air.pressure_pa = 101325;
    QACTIVE_PUBLISH(&e->super, (void *)0);
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT32(0, qp_spy.incidents);
    fake_board_clock.now_ms = 61000;
    e = Q_NEW(EnvSampleEvt, ENV_SAMPLE_SIG);
    e->t_us = 0;
    e->air.temperature_dc = 300;
    e->air.pressure_pa = 101325;
    QACTIVE_PUBLISH(&e->super, (void *)0);
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT32(1, qp_spy.incidents);
    TEST_ASSERT_EQUAL(EVENT_TEMPERATURE, qp_spy.last_incident.event.type);
    TEST_ASSERT_EQUAL_INT32(300, qp_spy.last_incident.event.value);
}

/* The console asks before the AO runs (host tests of the CLI): ignored. */
static void test_config_before_the_ao_runs_is_ignored(void)
{
    qp_harness_reset(); /* the AO is gone */
    Controller_ctor(&button, &out);
    controller_config(&cfg, true);
    TEST_ASSERT_EQUAL(CONTROLLER_STARTING, controller_state());
}

/* LR5 step 6: the start-up of the product. A tick after the start the header;
 * the summary adds up both READYs; then the frame, and the settings of the
 * Journal pick the state. */
static void test_the_start_up_prints_header_and_summary(void)
{
    qp_harness_tick(1);
    TEST_ASSERT_EQUAL_STRING("\r\n========================================\r\n"
                             "hello from STM32 Nucleo-F411RE!\r\n",
                             fake_board_console);
    clear_console();
    ready(I2C_READY_SIG, 8U, 1U);
    TEST_ASSERT_EQUAL(CONTROLLER_STARTING, controller_state());
    TEST_ASSERT_EQUAL_STRING("", fake_board_console);
    cfg.mode = MODE_SITE;
    ready(JOURNAL_READY_SIG, 1U, 0U);
    TEST_ASSERT_EQUAL_STRING("SELFTEST,summary,FAIL,pass=9,fail=1\r\n"
                             "========================================\r\n",
                             fake_board_console);
    TEST_ASSERT_EQUAL(CONTROLLER_SITE, controller_state());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ignores_everything_while_starting);
    RUN_TEST(test_the_start_up_prints_header_and_summary);
    RUN_TEST(test_the_settings_pick_the_state_at_the_start);
    RUN_TEST(test_a_shock_is_one_line_and_one_event);
    RUN_TEST(test_disarmed_detects_nothing);
    RUN_TEST(test_settings_move_the_machine);
    RUN_TEST(test_a_threshold_applies_without_a_restart);
    RUN_TEST(test_sensor_loss_and_return_are_events);
    RUN_TEST(test_a_press_is_one_line_with_its_waiting_time);
    RUN_TEST(test_a_press_is_handled_disarmed_too);
    RUN_TEST(test_light_is_detected_in_site_mode);
    RUN_TEST(test_a_warm_cargo_is_an_event_after_the_hold_time);
    RUN_TEST(test_config_before_the_ao_runs_is_ignored);
    return UNITY_END();
}
