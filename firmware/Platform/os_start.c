/*
 * Start of FreeRTOS. LR5: the start of the product runs in the AOs (I2cBus,
 * Journal, Controller), so no start task is left: one line, then QF_run().
 */
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "board.h"
#include "qpc.h"

void board_start_os(void)
{
    /* Before the scheduler: board_console_write() sends by polling. */
    char line[80];
    (void)snprintf(line, sizeof line, "RTOS,OK,kernel=%s,tick_hz=%u,heap=%u\r\n",
                   tskKERNEL_VERSION_NUMBER, (unsigned)configTICK_RATE_HZ,
                   (unsigned)configTOTAL_HEAP_SIZE);
    board_console_write(line, strlen(line));
    /* LR5: QF_run() calls QF_onStartup() and vTaskStartScheduler(). */
    (void)QF_run();
    /* Only if the scheduler could not start (LR5: idle task static, no timers). */
    configASSERT(0);
    for (;;) {
    }
}
