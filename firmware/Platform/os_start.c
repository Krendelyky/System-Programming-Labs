/*
 * Start of FreeRTOS (LR4, first step): the whole LR3 super loop runs as one
 * task, so the product behaves as before while the kernel ticks underneath.
 * Later steps move parts of the loop into tasks of their own.
 */
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "board.h"

/* Words, not bytes. LR3 measured 1064 bytes of stack for the whole loop
 * (MEM command); 6 KB leaves room until uxTaskGetStackHighWaterMark says more. */
#define APP_TASK_STACK_WORDS 1536U
#define APP_TASK_PRIORITY    1U /* above idle only: the loop never blocks */

static void (*app_body)(void);

static void app_task(void *arg)
{
    (void)arg;
    char line[80];
    (void)snprintf(line, sizeof line, "RTOS,OK,kernel=%s,tick_hz=%u,heap=%u\r\n",
                   tskKERNEL_VERSION_NUMBER, (unsigned)configTICK_RATE_HZ,
                   (unsigned)configTOTAL_HEAP_SIZE);
    board_console_write(line, strlen(line));
    app_body(); /* never returns */
}

void board_start_os(void (*body)(void))
{
    app_body = body;
    const BaseType_t created =
        xTaskCreate(app_task, "app", APP_TASK_STACK_WORDS, NULL, APP_TASK_PRIORITY, NULL);
    configASSERT(created == pdPASS);
    vTaskStartScheduler();
    /* Only if the idle or timer task could not be created: heap too small. */
    configASSERT(0);
    for (;;) {
    }
}
