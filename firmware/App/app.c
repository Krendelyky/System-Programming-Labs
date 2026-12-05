#include "app.h"

#include <string.h>

#include "board.h"
#include "cli.h"
#include "events.h"
#include "monitor.h"
#include "ov7670.h"
#include "sched.h"
#include "selftest.h"
#include "sensors.h"

static void console_line(void *ctx, const char *line)
{
    (void)ctx;
    board_console_write(line, strlen(line));
    board_console_write("\r\n", 2);
}

static sensors_t sensors;
static sched_t sched;
static events_t events;
static config_t config;
static monitor_t monitor;

static bool task_console(void *ctx)
{
    (void)ctx;
    return cli_poll();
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

static bool task_monitor(void *ctx)
{
    return monitor_run(ctx, &sensors, board_micros());
}

/* One event per pass: printing a line takes milliseconds of UART time. */
static bool task_events(void *ctx)
{
    event_t e;
    if (!events_pop(ctx, &e)) {
        return false;
    }
    char line[96];
    event_format(line, sizeof line, &e);
    console_line(NULL, line);
    return true;
}

/* The main loop, in the order the tasks run within one pass. */
static sched_task_t tasks[] = {
    { .name = "accel", .period_ms = SENSORS_ACCEL_PERIOD_MS, .run = task_accel, .ctx = &sensors },
    { .name = "gyro", .period_ms = SENSORS_GYRO_PERIOD_MS, .run = task_gyro, .ctx = &sensors },
    { .name = "mag", .period_ms = SENSORS_MAG_PERIOD_MS, .run = task_mag, .ctx = &sensors },
    { .name = "baro", .period_ms = SENSORS_BARO_PERIOD_MS, .run = task_baro_start,
      .ctx = &sensors },
    { .name = "baro_poll", .run = task_baro_poll, .ctx = &sensors },
    { .name = "monitor", .run = task_monitor, .ctx = &monitor },
    { .name = "events", .run = task_events, .ctx = &events },
    { .name = "console", .run = task_console },
};

void app_start(void)
{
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
    console_line(NULL, "========================================");
    sensors_init(&sensors, board_i2c_sensors(), board_clock());
    events_init(&events, 0); /* the boot number comes with the journal */
    config = config_default();
    monitor_init(&monitor, &config, &events);
    cli_start();
    sched_init(&sched, tasks, sizeof tasks / sizeof tasks[0], board_clock(), board_micros);
}

void app_tick(void)
{
    sched_pass(&sched);
}

events_t *app_events(void)
{
    return &events;
}

/* Never returns, so the host tests cannot call it: excluded from coverage. */
/* LCOV_EXCL_START */
void app_run(void)
{
    app_start();
    for (;;) {
        app_tick();
    }
}
/* LCOV_EXCL_STOP */
