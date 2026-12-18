#include "app.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "button.h"
#include "cli.h"
#include "console.h"
#include "events.h"
#include "experiments.h"
#include "journal.h"
#include "light.h"
#include "monitor.h"
#include "os.h"
#include "ov7670.h"
#include "sched.h"
#include "selftest.h"
#include "sensors.h"
#include "settings.h"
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
static events_t events;
static settings_t settings;
static monitor_t monitor;
static journal_t journal;
static snapshot_t snapshot;
static w25q_t settings_flash;
static light_sensor_t light;
static button_t button;

/*
 * LR4: the journal (its queue of records and the flash operations it starts) is
 * shared by the events task and the journal writer. Waited for without a limit:
 * the holders never block on anything but the console and the SPI bus.
 */
static os_mutex_t journal_lock;
static os_task_t logger; /* woken when a record is queued */
static os_queue_t incidents; /* events -> camera: incidents waiting for a picture */

static void journal_lock_take(void)
{
    (void)os_mutex_take(journal_lock, OS_WAIT_FOREVER);
}

static void journal_lock_give(void)
{
    os_mutex_give(journal_lock);
}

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

static bool task_baro_start(void *ctx)
{
    return sensors_start_baro(ctx);
}

static bool task_baro_poll(void *ctx)
{
    return sensors_poll_baro(ctx);
}

static bool task_light(void *ctx)
{
    return light_sensor_read(ctx);
}

/* A row that only carries measurements: nobody runs it on the board. */
static bool task_none(void *ctx)
{
    (void)ctx;
    return false;
}

static bool task_monitor(void *ctx)
{
    return monitor_run(ctx, &sensors, board_micros());
}

static bool task_recover(void *ctx)
{
    return sensors_recover(ctx);
}

static bool task_journal(void *ctx)
{
    journal_lock_take();
    const bool worked = journal_task(ctx);
    journal_lock_give();
    return worked;
}

static void log_mark(const char *name)
{
    char t[24], line[96];
    event_format_time(t, sizeof t, board_micros());
    (void)snprintf(line, sizeof line, "EVT t_us=%s name=%s", t, name);
    console_line(NULL, line);
}

/* Sensor loss and return are logged but are no reason for a picture. */
static bool is_incident(event_type_t type)
{
    return type != EVENT_SENSOR_LOST && type != EVENT_SENSOR_BACK;
}

/*
 * DBG_MARKER (PB0) for FR-09 on the logic analyzer: every incident holds the
 * marker from the moment it gets into the event queue until its snapshot is
 * done (or refused: rate limit, busy buffer, full camera queue). The first VSYNC
 * edge inside the pulse starts the frame. LR4: the console holds the same pin
 * around a command (marker.h); an overlap makes the pulse longer, never shorter,
 * so FR-09 is measured with the console quiet.
 */
static void on_event_pushed(void *ctx, const event_t *e)
{
    (void)ctx;
    if (is_incident(e->type)) {
        marker_hold();
    }
}

/* A record for the journal writer, frame or not; wakes the writer. */
static void record(const event_t *e, const uint8_t *frame)
{
    const bool queued = journal_add(&journal, e, frame, frame != NULL ? SNAPSHOT_SIZE : 0U);
    if (queued && logger != NULL) {
        os_notify(logger);
    }
}

/*
 * One event per pass: the EVT line at once (FR-13), then the record. LR4: an
 * incident goes to the camera task instead, which adds the record with its
 * picture (FR-09). With the incident queue full the incident is recorded
 * without a picture and counted like a rate-limited one.
 */
static bool task_events(void *ctx)
{
    event_t e;
    if (!events_pop(ctx, &e)) {
        return false;
    }
    char line[96];
    event_format(line, sizeof line, &e);
    console_line(NULL, line);
    if (is_incident(e.type) && os_queue_send(incidents, &e, 0U)) {
        return true;
    }
    journal_lock_take();
    if (is_incident(e.type)) {
        snapshot.limited++;
        marker_release();
    }
    record(&e, NULL);
    journal_lock_give();
    return true;
}

/*
 * LR4 camera task: one incident from the queue -> picture -> record.
 *
 * The journal lock is held over the capture: the frame buffer may still be in a
 * record the writer has not finished, and only the lock makes "is it still in
 * use" and "take a new frame" one step. The writer waits for the frame
 * (0.4-0.8 s), as it did in the super loop; priority inheritance lifts this task
 * to the writer's level meanwhile.
 */
static bool task_snapshot(void *ctx)
{
    event_t e;
    if (!os_queue_receive(*(os_queue_t *)ctx, &e, 0U)) {
        return false;
    }
    journal_lock_take();
    const uint32_t taken = snapshot.taken;
    const uint8_t *frame =
        snapshot_take(&snapshot, &journal, board_clock()->now_ms(board_clock()->ctx));
    marker_release();
    if (snapshot.taken != taken) {
        log_mark("capture_done");
    }
    record(&e, frame);
    journal_lock_give();
    return true;
}

/* B1 pressed: one EVT line, value = how long the press waited for the loop (us). */
static bool task_button(void *ctx)
{
    uint64_t pressed_us;
    uint32_t latency_us;
    if (!button_take(ctx, board_micros(), &pressed_us, &latency_us)) {
        return false;
    }
    char t[24], line[96];
    event_format_time(t, sizeof t, pressed_us);
    (void)snprintf(line, sizeof line, "EVT t_us=%s name=button boot=%lu value=%lu", t,
                   (unsigned long)journal.boot, (unsigned long)latency_us);
    console_line(NULL, line);
    return true;
}

/* The task table (LR3: the super loop). LR4: every entry is run by the OS task
 * of its group, assigned in app_start() (docs/rtos-design.md). */
static sched_task_t tasks[] = {
    { .name = "accel", .period_ms = SENSORS_ACCEL_PERIOD_MS, .run = task_accel, .ctx = &sensors },
    { .name = "gyro", .period_ms = SENSORS_GYRO_PERIOD_MS, .run = task_gyro, .ctx = &sensors },
    { .name = "mag", .period_ms = SENSORS_MAG_PERIOD_MS, .run = task_mag, .ctx = &sensors },
    { .name = "baro", .period_ms = SENSORS_BARO_PERIOD_MS, .run = task_baro_start,
      .ctx = &sensors },
    { .name = "baro_poll", .run = task_baro_poll, .ctx = &sensors },
    { .name = "light", .period_ms = LIGHT_PERIOD_MS, .run = task_light, .ctx = &light },
    { .name = "recover", .period_ms = SENSORS_RECOVERY_PERIOD_MS, .run = task_recover,
      .ctx = &sensors },
    { .name = "monitor", .run = task_monitor, .ctx = &monitor },
    { .name = "events", .run = task_events, .ctx = &events },
    { .name = "snapshot", .run = task_snapshot, .ctx = &incidents },
    { .name = "button", .run = task_button, .ctx = &button },
    { .name = "journal", .run = task_journal, .ctx = &journal },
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
 * first waits for one notification, sent once app_start() has set up everything
 * (start_tasks). Until then they cannot see half-initialised data.
 */
#define APP_MAX_TASKS 12U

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

/* LR5: the detectors (monitor), run by the Imu AO once the reads of a period
 * are back (imu_cycle below); the reads themselves are Imu's (App/imu.c). */
#define GROUP_IMU 1U

/* Barometer, once a second (FR-04, FR-05): starts a conversion, then sleeps
 * until each of its two steps can be collected instead of polling. */
#define GROUP_BARO            2U
#define BARO_TASK_PRIORITY    4U
#define BARO_TASK_STACK_WORDS 256U

static void baro_task(void *arg)
{
    (void)arg;
    wait_for_start();
    os_period_t period;
    os_period_start(&period);
    for (;;) {
        os_period_wait(&period, SENSORS_BARO_PERIOD_MS);
        (void)sched_run_group(&sched, GROUP_BARO);
        while (sensors_baro_busy(&sensors)) {
            os_delay_ms(sensors_baro_wait_ms(&sensors));
            (void)sched_run_group(&sched, GROUP_BARO);
        }
    }
}
/* Events from the queue: EVT line, snapshot of an incident, record for the
 * journal (FR-09, FR-10, FR-13). Sleeps while the queue is empty. */
#define GROUP_EVENTS            3U
#define EVENTS_TASK_PRIORITY    3U
#define EVENTS_TASK_STACK_WORDS 512U

static void events_task(void *arg)
{
    (void)arg;
    wait_for_start();
    for (;;) {
        (void)events_wait(&events, OS_WAIT_FOREVER);
        (void)sched_run_group(&sched, GROUP_EVENTS);
    }
}

/* Journal writer (FR-10): one flash step per run. Polls a running erase or
 * program every millisecond, waits 10 ms after a flash error (the journal backs
 * off on its own), sleeps until notified when there is nothing to write. */
#define GROUP_LOGGER            4U
#define LOGGER_TASK_PRIORITY    2U
#define LOGGER_TASK_STACK_WORDS 384U
#define LOGGER_POLL_MS          1U
#define LOGGER_RETRY_MS         10U

static void logger_task(void *arg)
{
    (void)arg;
    wait_for_start();
    for (;;) {
        if (sched_run_group(&sched, GROUP_LOGGER)) {
            os_delay_ms(LOGGER_POLL_MS);
            continue;
        }
        journal_lock_take();
        const bool idle = journal_idle(&journal);
        journal_lock_give();
        if (idle) {
            (void)os_notify_wait(OS_WAIT_FOREVER);
        } else {
            os_delay_ms(LOGGER_RETRY_MS);
        }
    }
}

/* Lost sensors, once a second (FR-12): bus reset and a new init. Apart from the
 * IMU task, so a dead bus costs the sensor tasks only the I2C mutex wait (O-4). */
#define GROUP_RECOVERY            5U
#define RECOVERY_TASK_PRIORITY    2U
#define RECOVERY_TASK_STACK_WORDS 384U

static void recovery_task(void *arg)
{
    (void)arg;
    wait_for_start();
    os_period_t period;
    os_period_start(&period);
    for (;;) {
        os_period_wait(&period, SENSORS_RECOVERY_PERIOD_MS);
        (void)sched_run_group(&sched, GROUP_RECOVERY);
    }
}

/* B1 (the reaction metric of LR3): woken by the EXTI interrupt, prints the EVT
 * line with the time the press waited for it. */
#define GROUP_BUTTON            7U
#define BUTTON_TASK_PRIORITY    5U
#define BUTTON_TASK_STACK_WORDS 256U

static void button_task(void *arg)
{
    (void)arg;
    wait_for_start();
    for (;;) {
        (void)os_notify_wait(OS_WAIT_FOREVER);
        (void)sched_run_group(&sched, GROUP_BUTTON);
    }
}

/* Camera, at the lowest priority (FR-08, FR-09): the picture of an incident and
 * the light sample once a second. A frame holds the CPU for 0.4-0.8 s, so every
 * other task must be able to run while this one waits for VSYNC (O-2). */
#define GROUP_CAMERA            8U
#define CAMERA_TASK_PRIORITY    1U
#define CAMERA_TASK_STACK_WORDS 512U
#define INCIDENT_QUEUE_LEN      4U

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

static os_task_t button_waker;

/* Interrupt context (board_button_fn_t): the debounce as in LR3, then a wake-up
 * for the button task if a press waits. */
static void on_button_edge(void *ctx, uint64_t t_us, bool pressed)
{
    button_t *b = ctx;
    button_edge(b, t_us, pressed);
    if (b->pending && button_waker != NULL) {
        os_notify_from_isr(button_waker);
    }
}

/* ------------------------------------------------ LR5: the Imu AO's sink */
static sched_task_t *imu_row[IMU_KIND_COUNT];

static void imu_rows(void)
{
    static const char *const names[IMU_KIND_COUNT] = { "accel", "gyro", "mag", "i2c_wait" };
    for (size_t k = 0; k < IMU_KIND_COUNT; k++) {
        imu_row[k] = sched_find(&sched, names[k]);
    }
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

/* The detectors read sensors_t (App/monitor.c), as they did in LR4. */
static void imu_sample(void *ctx, imu_kind_t kind, const vec3_t *v)
{
    (void)ctx;
    switch (kind) {
    case IMU_ACCEL:
        sensors.accel_mg = *v;
        sensors.accel_count++;
        break;
    case IMU_GYRO:
        sensors.rate_mdps = *v;
        sensors.rate_count++;
        break;
    case IMU_MAG:
        sensors.mag_mgauss = *v;
        sensors.mag_count++;
        break;
    default:
        break;
    }
}

static void imu_cycle(void *ctx)
{
    (void)ctx;
    (void)sched_run_group(&sched, GROUP_IMU);
}

static void imu_sensor(void *ctx, uint8_t addr7, bool lost)
{
    (void)ctx;
    (void)events_push(&events, lost ? EVENT_SENSOR_LOST : EVENT_SENSOR_BACK, board_micros(),
                      addr7);
}

static const imu_sink_t imu_sink = {
    .started = imu_started,
    .spent = imu_spent,
    .sample = imu_sample,
    .cycle = imu_cycle,
    .sensor = imu_sensor,
    .ctx = NULL,
};

const imu_sink_t *app_imu_sink(void)
{
    return &imu_sink;
}

void app_start(void)
{
    spawned_count = 0;
    marker_init();
    journal_lock = os_mutex_create();
    const selftest_env_t env = {
        .i2c = board_i2c_sensors(),
        .flash = board_spi_flash(),
        .clk = board_clock(),
        .print = console_line,
        .print_ctx = NULL,
    };

    console_line(NULL, "");
    console_line(NULL, "========================================");
    console_line(NULL, "hello from STM32 Nucleo-F411RE!");
    /* The camera answers on SCCB only after power-up and reset. */
    (void)ov7670_hard_reset(board_cam_reset(), board_cam_pwdn(), board_clock());
    (void)selftest_scan_i2c(&env);
    (void)selftest_run(&env);
    /* Slow PCLK down to what the polling frame capture keeps up with. */
    const ov7670_t cam = { .bus = board_i2c_sensors(), .addr = BOARD_ADDR_OV7670 };
    (void)ov7670_write_reg(&cam, OV7670_REG_CLKRC, BOARD_CAM_CLKRC);
    sensors_init(&sensors, board_i2c_sensors(), board_clock());
    /* LR5, until Env (step 4): the recovery task probes only the barometer;
     * the LSM303D and the L3GD20 belong to the Imu AO, which probes them itself. */
    sensors.imu_owned = true;
    assign("baro", GROUP_BARO);
    assign("baro_poll", GROUP_BARO);
    spawn(baro_task, "baro", BARO_TASK_STACK_WORDS, BARO_TASK_PRIORITY);
    assign("recover", GROUP_RECOVERY);
    spawn(recovery_task, "recovery", RECOVERY_TASK_STACK_WORDS, RECOVERY_TASK_PRIORITY);
    const bus_status_t st = journal_init(&journal, board_spi_flash(), board_clock());
    assign("journal", GROUP_LOGGER);
    logger = spawn(logger_task, "logger", LOGGER_TASK_STACK_WORDS, LOGGER_TASK_PRIORITY);
    char line[96];
    (void)snprintf(line, sizeof line, "JOURNAL,%s,boot=%lu,records=%lu", bus_status_str(st),
                   (unsigned long)journal.boot, (unsigned long)journal_count(&journal));
    console_line(NULL, line);
    events_init(&events, journal.boot);
    events_on_push(&events, on_event_pushed, NULL);
    assign("events", GROUP_EVENTS);
    spawn(events_task, "events", EVENTS_TASK_STACK_WORDS, EVENTS_TASK_PRIORITY);
    experiments_start(&events); /* nothing unless built with EXP=<name> */
    sensors.events = &events;
    snapshot_init(&snapshot);
    /* Independent of the journal: a seal must not depend on the boot counter. */
    const bus_status_t read =
        settings_open(&settings, &settings_flash, board_spi_flash(), board_clock());
    if (read != BUS_OK) {
        (void)snprintf(line, sizeof line, "CFG,WARN,settings not read, locked, err=%s",
                       bus_status_str(read));
        console_line(NULL, line);
    }
    console_line(NULL, "========================================");
    monitor_init(&monitor, &settings.cfg, &events);
    light_sensor_init(&light, board_i2c_sensors(), BOARD_ADDR_OV7670);
    monitor.light = &light;
    incidents = os_queue_create(INCIDENT_QUEUE_LEN, sizeof(event_t));
    assign("snapshot", GROUP_CAMERA);
    assign("light", GROUP_CAMERA);
    spawn(camera_task, "camera", CAMERA_TASK_STACK_WORDS, CAMERA_TASK_PRIORITY);
    /* LR5: accel, gyro and mag have no group: the Imu AO reads them and records
     * their STAT lines (imu_started, imu_spent). */
    assign("monitor", GROUP_IMU);
    const cli_product_t product = {
        .settings = &settings,
        .monitor = &monitor,
        .flash = &settings_flash,
        .journal = &journal,
        .sched = &sched,
        .snapshot = &snapshot,
        .sensors = &sensors,
        .events = &events,
        .button = &button,
        .flash_lock = journal_lock,
    };
    cli_bind(&product);
    assign("console", GROUP_CONSOLE);
    static const console_hooks_t console_hooks = { .start = cli_start, .line = app_console_line };
    console_start(&console_hooks); /* banner, then the typed lines run */
    metrics_start(); /* the task the swcost command measures against */
    button_init(&button);
    assign("button", GROUP_BUTTON);
    button_waker = spawn(button_task, "button", BUTTON_TASK_STACK_WORDS, BUTTON_TASK_PRIORITY);
    /* Periods on the kernel clock: a task woken on a tick is never "early". */
    sched_init(&sched, tasks, TASK_COUNT, os_clock(), board_micros);
    sched_use_kernel_time(&sched, os_task_cpu_us, os_idle_us);
    imu_rows(); /* after sched_init(): the rows are looked up in the table */
    start_tasks();
    /* Only now: a press before the start would be taken for the start signal. */
    board_button_on_edge(on_button_edge, &button);
}

void app_tick(void)
{
    sched_run_all(&sched);
}

const sensors_t *app_sensors(void)
{
    return &sensors;
}

events_t *app_events(void)
{
    return &events;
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

const button_t *app_button(void)
{
    return &button;
}

/* LR4: nothing is left of the super loop; the OS tasks run the table. */
void app_run(void)
{
    app_start();
}
