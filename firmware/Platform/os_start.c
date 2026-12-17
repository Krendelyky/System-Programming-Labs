/*
 * Start of FreeRTOS. This task only runs the start of the product (app_run:
 * self-test, setup, creation of the OS tasks) and then deletes itself, which
 * gives its stack back to the heap.
 */
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "board.h"
#include "qpc.h"

/* Words, not bytes. LR3 measured 1064 bytes of stack for the whole loop
 * (MEM command); 6 KB leaves room until uxTaskGetStackHighWaterMark says more.
 * Freed once the start is over. */
#define APP_TASK_STACK_WORDS 1536U
#define APP_TASK_PRIORITY    1U /* the OS tasks it creates wait for its signal */

static void (*app_body)(void);

static void app_task(void *arg)
{
    (void)arg;
    char line[80];
    (void)snprintf(line, sizeof line, "RTOS,OK,kernel=%s,tick_hz=%u,heap=%u\r\n",
                   tskKERNEL_VERSION_NUMBER, (unsigned)configTICK_RATE_HZ,
                   (unsigned)configTOTAL_HEAP_SIZE);
    board_console_write(line, strlen(line));
    app_body();
    vTaskDelete(NULL); /* the idle task frees the stack */
}

void board_start_os(void (*body)(void))
{
    app_body = body;
    const BaseType_t created =
        xTaskCreate(app_task, "app", APP_TASK_STACK_WORDS, NULL, APP_TASK_PRIORITY, NULL);
    configASSERT(created == pdPASS);
    /* LR5: QF_run() calls QF_onStartup() and vTaskStartScheduler(). */
    (void)QF_run();
    /* Only if the idle or timer task could not be created: heap too small. */
    configASSERT(0);
    for (;;) {
    }
}
