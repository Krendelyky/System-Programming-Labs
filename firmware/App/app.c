#include "app.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "button.h"
#include "cli.h"
#include "console.h"
#include "controller.h"
#include "events.h"
#include "experiments.h"
#include "journal.h"
#include "journal_ao.h"
#include "camera.h"
#include "light.h"
#include "os.h"
#include "ov7670.h"
#include "sched.h"
#include "selftest.h"
#include "sensors.h"
#include "settings.h"
#include "signals.h"
#include "marker.h"
#include "metrics.h"
#include "snapshot.h"

/* LR5: one PRINT event per line to the Console AO; the task never waits for
 * the UART. Lines of different tasks never mix. */
static void console_line(void *ctx, const char *line)
{
    (void)ctx;
    console_print(line);
}

static sensors_t sensors;
static sched_t sched;
static settings_t settings;
static journal_t journal;
static snapshot_t snapshot;
static w25q_t settings_flash;
static button_t button;


/* LR5: the line the Console AO got, run as the "console" entry of the table so
 * the STAT console line keeps measuring the commands. */
#define GROUP_CONSOLE 6U

static const char *console_pending;
static bool console_pending_too_long;
static QEvt const *console_pending_evt; /* LR5 step 8: a reply of another AO */

static bool task_console(void *ctx)
{
    (void)ctx;
    if (console_pending_evt != NULL) {
        QEvt const *e = console_pending_evt;
        console_pending_evt = NULL;
        cli_event(e);
        return true;
    }
    if (console_pending == NULL) {
        return false;
    }
    const char *line = console_pending;
    console_pending = NULL;
    cli_line(line, console_pending_too_long);
    return true;
}

void app_console_line(const char *text, bool too_long)
{
    console_pending = text;
    console_pending_too_long = too_long;
    (void)sched_run_group(&sched, GROUP_CONSOLE);
    console_pending = NULL;
}

void app_console_event(QEvt const *e)
{
    console_pending_evt = e;
    (void)sched_run_group(&sched, GROUP_CONSOLE);
    console_pending_evt = NULL;
}

static bool task_accel(void *ctx)
{
    return sensors_read_accel(ctx);
}

static bool task_gyro(void *ctx)
{
    return sensors_read_gyro(ctx);
}

static bool task_mag(void *ctx)
{
    return sensors_read_mag(ctx);
}

/* A row that only carries measurements: nobody runs it on the board. */
static bool task_none(void *ctx)
{
    (void)ctx;
    return false;
}

/* The task table (LR3: the super loop). LR4: every entry is run by the OS task
 * of its group, assigned in app_init() (docs/rtos-design.md). */
static sched_task_t tasks[] = {
    { .name = "accel", .period_ms = SENSORS_ACCEL_PERIOD_MS, .run = task_accel, .ctx = &sensors },
    { .name = "gyro", .period_ms = SENSORS_GYRO_PERIOD_MS, .run = task_gyro, .ctx = &sensors },
    { .name = "mag", .period_ms = SENSORS_MAG_PERIOD_MS, .run = task_mag, .ctx = &sensors },
    /* LR5: the rows of the barometer only carry the measurements of the Env AO. */
    { .name = "baro", .period_ms = ENV_PERIOD_MS, .run = task_none },
    { .name = "baro_poll", .run = task_none },
    /* LR5: the rows of the Camera only carry its measurements. */
    { .name = "light", .period_ms = LIGHT_PERIOD_MS, .run = task_none },
    /* LR5: the rows of the Controller only carry its measurements. */
    { .name = "monitor", .run = task_none },
    { .name = "events", .run = task_none },
    { .name = "snapshot", .run = task_none },
    { .name = "button", .run = task_none },
    /* LR5: the row of the Journal AO only carries its measurements. */
    { .name = "journal", .run = task_none },
    { .name = "console", .run = task_console },
    /* LR5: from I2C_REQ to I2C_DONE, the wait for the bus (was the I2C mutex). */
    { .name = "i2c_wait", .run = task_none },
};

#define TASK_COUNT (sizeof tasks / sizeof tasks[0])

static void assign(const char *name, uint8_t group)
{
    (void)sched_set_group(tasks, TASK_COUNT, name, group);
}

/* ------------------------------------------- LR5: the measurement rows */
/* The AOs count what they do in the rows of the task table (STAT lines); the
 * work itself is theirs, no OS task of the table runs it. */
static sched_task_t *imu_row[IMU_KIND_COUNT];
static sched_task_t *env_row[ENV_KIND_COUNT];
static sched_task_t *ctl_row[CONTROLLER_KIND_COUNT];
static sched_task_t *journal_row;
static sched_task_t *camera_row[CAMERA_KIND_COUNT];

static void rows(void)
{
    static const char *const imu_names[IMU_KIND_COUNT] = { "accel", "gyro", "mag", "i2c_wait" };
    static const char *const env_names[ENV_KIND_COUNT] = { "baro", "baro_poll", "i2c_wait" };
    static const char *const ctl_names[CONTROLLER_KIND_COUNT] = { "monitor", "events", "button" };
    for (size_t k = 0; k < IMU_KIND_COUNT; k++) {
        imu_row[k] = sched_find(&sched, imu_names[k]);
    }
    for (size_t k = 0; k < ENV_KIND_COUNT; k++) {
        env_row[k] = sched_find(&sched, env_names[k]);
    }
    for (size_t k = 0; k < CONTROLLER_KIND_COUNT; k++) {
        ctl_row[k] = sched_find(&sched, ctl_names[k]);
    }
    journal_row = sched_find(&sched, "journal");
    camera_row[CAMERA_SNAPSHOT] = sched_find(&sched, "snapshot");
    camera_row[CAMERA_LIGHT] = sched_find(&sched, "light");
}

static void imu_started(void *ctx, imu_kind_t kind, uint64_t start_us, uint32_t missed, bool ran)
{
    (void)ctx;
    (void)ran; /* a lost device counts a run that did no work, as in LR4 */
    sched_note_start(&sched, imu_row[kind], start_us, missed);
}

static void imu_spent(void *ctx, imu_kind_t kind, uint32_t spent_us)
{
    (void)ctx;
    sched_note_spent(&sched, imu_row[kind], spent_us);
}

static const imu_meter_t imu_meter = {
    .started = imu_started,
    .spent = imu_spent,
    .ctx = NULL,
};

const imu_meter_t *app_imu_meter(void)
{
    return &imu_meter;
}

static void env_started(void *ctx, uint64_t start_us, uint32_t missed)
{
    (void)ctx;
    sched_note_start(&sched, env_row[ENV_START], start_us, missed);
}

static void env_spent(void *ctx, env_kind_t kind, uint32_t spent_us)
{
    (void)ctx;
    if (kind == ENV_BUS_WAIT) {
        return; /* the i2c_wait row is Imu's: two AOs must not write one row */
    }
    sched_note_spent(&sched, env_row[kind], spent_us);
}

static const env_meter_t env_meter = {
    .started = env_started,
    .spent = env_spent,
    .ctx = NULL,
};

const env_meter_t *app_env_meter(void)
{
    return &env_meter;
}

static void controller_ran(void *ctx, controller_kind_t kind, uint64_t start_us, uint32_t spent_us)
{
    (void)ctx;
    sched_note_start(&sched, ctl_row[kind], start_us, 0U);
    sched_note_spent(&sched, ctl_row[kind], spent_us);
}

static void started(void *ctx);

static const controller_out_t controller_out = {
    .ran = controller_ran,
    .started = started,
    .ctx = NULL,
};

const controller_out_t *app_controller_out(void)
{
    return &controller_out;
}

static void journal_ran(void *ctx, uint64_t start_us, uint32_t spent_us)
{
    (void)ctx;
    sched_note_start(&sched, journal_row, start_us, 0U);
    sched_note_spent(&sched, journal_row, spent_us);
}

static const journal_meter_t journal_meter = {
    .ran = journal_ran,
    .ctx = NULL,
};

const journal_meter_t *app_journal_meter(void)
{
    return &journal_meter;
}

static void camera_ran(void *ctx, camera_kind_t kind, uint64_t start_us, uint32_t spent_us)
{
    (void)ctx;
    sched_note_start(&sched, camera_row[kind], start_us, 0U);
    sched_note_spent(&sched, camera_row[kind], spent_us);
}

static const camera_meter_t camera_meter = { .ran = camera_ran, .ctx = NULL };

const camera_meter_t *app_camera_meter(void)
{
    return &camera_meter;
}

snapshot_t *app_camera_snapshot(void)
{
    return &snapshot;
}

/* ------------------------------------------------ LR5: the start-up */
/*
 * The start-up of LR4 (one task: self-test, journal, settings) is split
 * between the owners of the buses (docs/qp-design.md, "Старт"): I2cBus runs
 * i2c_startup, the Journal flash_startup, each in its starting state, and the
 * Controller prints the header and the summary around them. The delays of the
 * self-test block only the AO that runs it (kernel clock): the Console prints
 * meanwhile.
 */
static void i2c_startup(void *ctx, selftest_count_t *c)
{
    (void)ctx;
    const selftest_env_t env = {
        .i2c = board_i2c_sensors(),
        .flash = NULL,
        .clk = os_clock(),
        .print = console_line,
        .print_ctx = NULL,
    };
    /* The camera answers on SCCB only after power-up and reset. */
    (void)ov7670_hard_reset(board_cam_reset(), board_cam_pwdn(), os_clock());
    /* A reset of the MCU in the middle of an exchange leaves a slave holding
     * SDA low: nine clocks and a STOP give the bus back (seen on the stand as
     * "No I2C ACK" at boot). */
    (void)board_i2c_sensors_reset();
    (void)selftest_scan_i2c(&env);
    selftest_run_i2c(&env, c);
    /* Slow PCLK down to what the polling frame capture keeps up with. */
    const ov7670_t cam = { .bus = board_i2c_sensors(), .addr = BOARD_ADDR_OV7670 };
    (void)ov7670_write_reg(&cam, OV7670_REG_CLKRC, BOARD_CAM_CLKRC);
}

static void flash_startup(void *ctx, selftest_count_t *c, uint32_t *boot, config_t *cfg)
{
    (void)ctx;
    const selftest_env_t env = {
        .i2c = NULL,
        .flash = board_spi_flash(),
        .clk = os_clock(),
        .print = console_line,
        .print_ctx = NULL,
    };
    selftest_run_flash(&env, c);
    const bus_status_t st = journal_init(&journal, board_spi_flash(), board_clock());
    char line[96];
    (void)snprintf(line, sizeof line, "JOURNAL,%s,boot=%lu,records=%lu", bus_status_str(st),
                   (unsigned long)journal.boot, (unsigned long)journal_count(&journal));
    console_line(NULL, line);
    /* Independent of the journal: a seal must not depend on the boot counter. */
    const bus_status_t read =
        settings_open(&settings, &settings_flash, board_spi_flash(), board_clock());
    if (read != BUS_OK) {
        (void)snprintf(line, sizeof line, "CFG,WARN,settings not read, locked, err=%s",
                       bus_status_str(read));
        console_line(NULL, line);
    }
    *boot = journal.boot;
    *cfg = settings.cfg;
}

/* The summary is printed: the console takes commands, the camera task and the
 * button start, Imu and Env may use the bus. */
static void started(void *ctx)
{
    (void)ctx;
    experiments_start(); /* nothing unless built with EXP=<name> */
    static const console_hooks_t console_hooks = {
        .start = cli_start, .line = app_console_line, .event = app_console_event
    };
    console_start(&console_hooks); /* banner, then the typed lines run */
    /* B1: the interrupt debounces, the Controller gets every accepted press as
     * BUTTON. Only now: a press before the start is no start signal. */
    board_button_to(AO_Controller, BUTTON_SIG);
    board_button_on_edge(button_edge, &button);
    /* Imu and Env may use the bus now (an AO that does not run, in the host
     * tests, is not told). */
    static const QEvt imu_start = QEVT_INITIALIZER(IMU_START_SIG);
    static const QEvt env_start = QEVT_INITIALIZER(ENV_START_SIG);
    static const QEvt camera_start = QEVT_INITIALIZER(CAMERA_START_SIG);
    if (AO_Imu->prio != 0U) {
        QACTIVE_POST(AO_Imu, &imu_start, (void *)0);
    }
    if (AO_Env->prio != 0U) {
        QACTIVE_POST(AO_Env, &env_start, (void *)0);
    }
    if (AO_Camera->prio != 0U) {
        QACTIVE_POST(AO_Camera, &camera_start, (void *)0);
    }
}

static const i2c_bus_startup_t i2c_startup_hook = { .run = i2c_startup, .ctx = NULL };
static const journal_startup_t flash_startup_hook = { .open = flash_startup, .ctx = NULL };

const i2c_bus_startup_t *app_i2c_startup(void)
{
    return &i2c_startup_hook;
}

const journal_startup_t *app_journal_startup(void)
{
    return &flash_startup_hook;
}

void app_init(void)
{
    marker_init();
    snapshot_init(&snapshot);
    /* LR5: accel, gyro, mag, baro, baro_poll, monitor, events, button and
     * journal have no group: the AOs do that work and count it in their rows
     * (rows()). */
    const cli_product_t product = {
        .settings = &settings,
        .flash = &settings_flash,
        .journal = &journal,
        .sched = &sched,
        .snapshot = &snapshot,
        .sensors = &sensors,
        .events_dropped = controller_events_lost(),
        .button = &button,
    };
    cli_bind(&product);
    assign("console", GROUP_CONSOLE);
    metrics_start(); /* the task the swcost command measures against */
    button_init(&button);
    /* Periods on the kernel clock: a task woken on a tick is never "early". */
    sched_init(&sched, tasks, TASK_COUNT, os_clock(), board_micros);
    sched_use_kernel_time(&sched, os_task_cpu_us, os_idle_us);
    rows(); /* after sched_init(): the rows are looked up in the table */
}

void app_tick(void)
{
    sched_run_all(&sched);
}

const sensors_t *app_sensors(void)
{
    return &sensors;
}

journal_t *app_journal(void)
{
    return &journal;
}

const snapshot_t *app_snapshot(void)
{
    return &snapshot;
}

sched_t *app_sched(void)
{
    return &sched;
}

button_t *app_button(void)
{
    return &button;
}

