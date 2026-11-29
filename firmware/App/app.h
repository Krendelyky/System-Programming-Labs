/*
 * Application entry. Core/Src/main.c calls board_init() and then app_run()
 * inside its USER CODE sections; nothing else of the product lives in main.c.
 */
#ifndef APP_APP_H
#define APP_APP_H

/* Boot sequence: banner, camera reset, I2C scan, self-test, console prompt. */
void app_start(void);

/* One pass of the main loop: serve the UART console (App/cli.c). */
void app_tick(void);

/* app_start(), then app_tick() forever. Never returns. */
void app_run(void);

#endif /* APP_APP_H */
