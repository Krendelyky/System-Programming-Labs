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
static light_sensor_t light;
static button_t button;

static os_queue_t incidents; /* Controller -> camera: incidents waiting for a picture */

/* LR5: the line the Console AO got, run as the "console" entry of the table so
 * the STAT console line keeps measuring the commands. */
#define GROUP_CONSOLE 6U

static const char *console_pending;
static bool console_pending_too_long;

static bool task_console(void *ctx)
{
    (void)ctx;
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

/* The camera task reads the exposure; a new brightness goes to the Controller. */
static bool task_light(void *ctx)
{
    light_sensor_t *l = ctx;
    const bool worked = light_sensor_read(l);
    if (worked) {
        controller_light(l->darkness);
    }
    return worked;
}

/* A row that only carries measurements: nobody runs it on the board. */
static bool task_none(void *ctx)
{
    (void)ctx;
    return false;
}

static void log_mark(const char *name)
{
    char t[24], line[96];
    event_format_time(t, sizeof t, board_micros());
    (void)snprintf(line, sizeof line, "EVT t_us=%s name=%s", t, name);
    console_line(NULL, line);
}

/*
 * LR5, temporary until Camera is an AO (step 7, docs/qp-design.md): where the
 * Controller hands an event until Camera takes INCIDENT itself. The Controller
 * never waits. A sensor lost or back goes to the Journal at once (LOG_REQ, no
 * picture). An incident goes to the camera task through its queue, and the
 * camera task sends it to the Journal with the picture (FR-09); a full queue
 * sends it at once without a picture, counted as a limited one. A record that
 * cannot be sent is dropped and counted.
 *
 * DBG_MARKER (PB0) for FR-09 on the logic analyzer: every incident holds the
 * marker from the moment it is raised until its snapshot is done (or refused:
 * rate limit, busy buffer, full queue). The first VSYNC edge inside the pulse
 * starts the frame. LR4: the console holds the same pin around a command
 * (marker.h); an overlap makes the pulse longer, never shorter, so FR-09 is
 * measured with the console quiet.
 */
static volatile uint32_t events_dropped;

static void controller_event(void *ctx, const event_t *e)
{
    (void)ctx;
    if (!event_is_incident(e->type)) {
        if (!journal_log(e)) {
            events_dropped++;
        }
        return;
    }
    marker_hold();
    if (os_queue_send(incidents, e, 0U)) {
        return;
    }
    snapshot.limited++;
    marker_release();
    if (!journal_log(e)) {
        events_dropped++;
    }
}

/*
 * Camera task: one incident from the queue -> picture -> record. The frame
 * buffer is the Journal's while a record reads it (journal_frame_busy): no new
 * frame is taken over it, the incident is recorded without one (snap_busy).
 */
static bool task_snapshot(void *ctx)
{
    event_t e;
    if (!os_queue_receive(*(os_queue_t *)ctx, &e, 0U)) {
        return false;
    }
    const uint32_t taken = snapshot.taken;
    const uint8_t *frame = snapshot_take(&snapshot, journal_frame_busy(),
                                         board_clock()->now_ms(board_clock()->ctx));
    marker_release();
    if (snapshot.taken != taken) {
        log_mark("capture_done");
    }
    if (!journal_store(&e, frame, frame != NULL ? SNAPSHOT_SIZE : 0U)) {
        events_dropped++;
    }
    return true;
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
    { .name = "light", .period_ms = LIGHT_PERIOD_MS, .run = task_light, .ctx = &light },
    /* LR5: the rows of the Controller only carry its measurements. */
    { .name = "monitor", .run = task_none },
    { .name = "events", .run = task_none },
    { .name = "snapshot", .run = task_snapshot, .ctx = &incidents },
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

/*
 * LR4: OS tasks are created where their part of the product is set up, but each
 * first waits for one notification, sent once the start-up is over
 * (start_tasks). Until then they cannot see half-initialised data.
 */
#define APP_MAX_TASKS 8U

static os_task_t spawned[APP_MAX_TASKS];
static size_t spawned_count;

static os_task_t spawn(void (*fn)(void *), const char *name, uint32_t stack_words,
                       unsigned priority)
{
    os_task_t t = os_task_create(fn, name, stack_words, priority, NULL);
    if (spawned_count < APP_MAX_TASKS) {
        spawned[spawned_count++] = t;
    }
    return t;
}

static void start_tasks(void)
{
    for (size_t i = 0; i < spawned_count; i++) {
        os_notify(spawned[i]);
    }
}

/* The task bodies never return, so the host tests cannot call them. */
/* LCOV_EXCL_START */
static void wait_for_start(void)
{
    while (!os_notify_wait(OS_WAIT_FOREVER)) {
    }
}

/* Camera, at the lowest priority (FR-08, FR-09): the picture of an incident and
 * the light sample once a second. A frame holds the CPU for 0.4-0.8 s, so every
 * other task must be able to run while this one waits for VSYNC (O-2). */
#define GROUP_CAMERA            8U
#define CAMERA_TASK_PRIORITY    1U
#define CAMERA_TASK_STACK_WORDS 512U
#define INCIDENT_QUEUE_LEN      8U

/* Time to the next periodic run of the camera group (the light sample). */
static uint32_t camera_idle_ms(void)
{
    const uint32_t now = os_now_ms();
    uint32_t wait = LIGHT_PERIOD_MS;
    for (size_t i = 0; i < sizeof tasks / sizeof tasks[0]; i++) {
        const sched_task_t *t = &tasks[i];
        if (t->group == GROUP_CAMERA && t->period_ms != 0U) {
            const int32_t left = (int32_t)(t->next_ms - now);
            if (left <= 0) {
                return 0U;
            }
            if ((uint32_t)left < wait) {
                wait = (uint32_t)left;
            }
        }
    }
    return wait;
}

static void camera_task(void *arg)
{
    (void)arg;
    wait_for_start();
    for (;;) {
        event_t e;
        (void)os_queue_peek(incidents, &e, camera_idle_ms());
        (void)sched_run_group(&sched, GROUP_CAMERA);
    }
}
/* LCOV_EXCL_STOP */

/* ------------------------------------------- LR5: the measurement rows */
/* The AOs count what they do in the rows of the task table (STAT lines); the
 * work itself is theirs, no OS task of the table runs it. */
static sched_task_t *imu_row[IMU_KIND_COUNT];
static sched_task_t *env_row[ENV_KIND_COUNT];
static sched_task_t *ctl_row[CONTROLLER_KIND_COUNT];
static sched_task_t *journal_row;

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
    .event = controller_event,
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
    static const console_hooks_t console_hooks = { .start = cli_start, .line = app_console_line };
    console_start(&console_hooks); /* banner, then the typed lines run */
    start_tasks();
    /* B1: the interrupt debounces, the Controller gets every accepted press as
     * BUTTON. Only now: a press before the start is no start signal. */
    board_button_to(AO_Controller, BUTTON_SIG);
    board_button_on_edge(button_edge, &button);
    /* Imu and Env may use the bus now (an AO that does not run, in the host
     * tests, is not told). */
    static const QEvt imu_start = QEVT_INITIALIZER(IMU_START_SIG);
    static const QEvt env_start = QEVT_INITIALIZER(ENV_START_SIG);
    if (AO_Imu->prio != 0U) {
        QACTIVE_POST(AO_Imu, &imu_start, (void *)0);
    }
    if (AO_Env->prio != 0U) {
        QACTIVE_POST(AO_Env, &env_start, (void *)0);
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
    spawned_count = 0;
    marker_init();
    snapshot_init(&snapshot);
    light_sensor_init(&light, board_i2c_sensors(), BOARD_ADDR_OV7670);
    incidents = os_queue_create(INCIDENT_QUEUE_LEN, sizeof(event_t));
    assign("snapshot", GROUP_CAMERA);
    assign("light", GROUP_CAMERA);
    spawn(camera_task, "camera", CAMERA_TASK_STACK_WORDS, CAMERA_TASK_PRIORITY);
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
        .events_dropped = &events_dropped,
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

