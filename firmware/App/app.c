#include "app.h"

#include <string.h>

#include "board.h"
#include "cli.h"
#include "ov7670.h"
#include "selftest.h"

static void console_line(void *ctx, const char *line)
{
    (void)ctx;
    board_console_write(line, strlen(line));
    board_console_write("\r\n", 2);
}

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
    cli_start();
}

void app_tick(void)
{
    cli_poll();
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
