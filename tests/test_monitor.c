#include <string.h>

#include "monitor.h"
#include "unity.h"

static config_t cfg;
static events_t events;
static monitor_t m;
static sensors_t s;
static uint64_t now_us;

void setUp(void)
{
    cfg = config_default();
    events_init(&events, 1);
    monitor_init(&m, &cfg, &events);
    memset(&s, 0, sizeof s);
    now_us = 1000000;
}

void tearDown(void) {}

static void accel(int32_t x, int32_t z)
{
    s.accel_mg = (vec3_t){ x, 0, z };
    s.accel_count++;
    now_us += 10000;
    (void)monitor_run(&m, &s, now_us);
}

static void rate(int32_t z_dps)
{
    s.rate_mdps = (vec3_t){ 0, 0, z_dps * 1000 };
    s.rate_count++;
    now_us += 10000;
    (void)monitor_run(&m, &s, now_us);
}

static void air(int32_t pressure_pa, int32_t temperature_dc)
{
    s.air = (bmp180_data_t){ .temperature_dc = temperature_dc, .pressure_pa = pressure_pa };
    s.air_count++;
    now_us += 1000000;
    (void)monitor_run(&m, &s, now_us);
}

static void expect(event_type_t type, int32_t value)
{
    event_t e;
    TEST_ASSERT_TRUE_MESSAGE(events_pop(&events, &e), event_name(type));
    TEST_ASSERT_EQUAL(type, e.type);
    TEST_ASSERT_EQUAL_INT32(value, e.value);
}

static void expect_none(void)
{
    TEST_ASSERT_EQUAL(0, events_pending(&events));
}

static void test_shock_and_rotation_become_events(void)
{
    accel(0, 1000);
    accel(0, 3500);
    accel(0, 1000);
    expect(EVENT_SHOCK, 3500);
    rate(100);
    rate(-420);
    rate(0);
    expect(EVENT_ROTATION, 420);
    expect_none();
}

static void test_tilt_becomes_an_event(void)
{
    accel(0, 1000);
    for (int i = 0; i < 110; i++) {
        accel(1000, 0);
    }
    expect(EVENT_TILT, 90);
    expect_none();
}

static void test_nothing_while_disarmed_and_pose_is_taken_on_arming(void)
{
    accel(0, 1000);
    cfg.armed = false;
    accel(0, 3500);
    accel(0, 1000);
    rate(450);
    rate(0);
    expect_none();
    cfg.armed = true; /* armed lying on the side: that is the reference now */
    for (int i = 0; i < 150; i++) {
        accel(1000, 0);
    }
    expect_none();
}

static void test_cargo_detectors_are_off_in_site_mode(void)
{
    cfg.mode = MODE_SITE;
    accel(0, 3500);
    accel(0, 1000);
    rate(450);
    rate(0);
    expect_none();
}

/* 6 m up (about 71 Pa) and a warm box for longer than a minute. */
static void test_climb_and_warm_box_become_events(void)
{
    air(100000, 50);
    air(99929, 50);
    event_t e;
    TEST_ASSERT_TRUE(events_pop(&events, &e));
    TEST_ASSERT_EQUAL(EVENT_ALTITUDE, e.type);
    TEST_ASSERT_INT32_WITHIN(3, 60, e.value);
    for (int i = 0; i < 62; i++) {
        air(99929, 120);
    }
    expect(EVENT_TEMPERATURE, 120);
    expect_none();
}

static void mag(int32_t x)
{
    s.mag_mgauss = (vec3_t){ x, 0, 400 };
    s.mag_count++;
    now_us += 160000;
    (void)monitor_run(&m, &s, now_us);
}

static void test_site_mode_reports_vibration_and_door(void)
{
    cfg.mode = MODE_SITE;
    for (int i = 0; i < 4; i++) {
        mag(0);
    }
    mag(300);
    mag(300);
    expect(EVENT_DOOR, 300);
    for (int i = 0; i <= 100; i++) {
        accel(i % 2 ? 300 : -300, 1000);
    }
    event_t e;
    TEST_ASSERT_TRUE(events_pop(&events, &e));
    TEST_ASSERT_EQUAL(EVENT_VIBRATION, e.type);
    TEST_ASSERT_INT32_WITHIN(5, 300, e.value);
    expect_none();
}

static light_sensor_t camera;

static void light(uint32_t darkness)
{
    m.light = &camera;
    camera.darkness = darkness;
    camera.count++;
    now_us += 1000000;
    (void)monitor_run(&m, &s, now_us);
}

static void test_site_mode_reports_light_switched_on(void)
{
    cfg.mode = MODE_SITE;
    for (unsigned i = 0; i < LIGHT_REFERENCE_SAMPLES; i++) {
        light(250000);
    }
    for (unsigned i = 0; i < LIGHT_CONFIRM_SAMPLES; i++) {
        light(100000);
    }
    expect(EVENT_LIGHT, 250);
    expect_none();
}

static void test_light_is_off_in_cargo_mode_and_without_a_camera(void)
{
    for (unsigned i = 0; i < LIGHT_REFERENCE_SAMPLES + LIGHT_CONFIRM_SAMPLES; i++) {
        light(i < LIGHT_REFERENCE_SAMPLES ? 250000 : 1000);
    }
    expect_none();
    m.light = NULL;
    TEST_ASSERT_FALSE(monitor_run(&m, &s, now_us));
}

static void test_a_sample_is_evaluated_once(void)
{
    accel(0, 1000);
    TEST_ASSERT_FALSE(monitor_run(&m, &s, now_us));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_shock_and_rotation_become_events);
    RUN_TEST(test_tilt_becomes_an_event);
    RUN_TEST(test_nothing_while_disarmed_and_pose_is_taken_on_arming);
    RUN_TEST(test_cargo_detectors_are_off_in_site_mode);
    RUN_TEST(test_climb_and_warm_box_become_events);
    RUN_TEST(test_site_mode_reports_vibration_and_door);
    RUN_TEST(test_site_mode_reports_light_switched_on);
    RUN_TEST(test_light_is_off_in_cargo_mode_and_without_a_camera);
    RUN_TEST(test_a_sample_is_evaluated_once);
    return UNITY_END();
}
