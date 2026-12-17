/*
 * FreeRTOS hooks (LR4): what the kernel calls when something is wrong, and the
 * tick hook. A fatal hook prints one FATAL line on the console and stops with
 * interrupts off, so the line is the last thing in the run log.
 */
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "board.h"
#include "qpc.h"
#include "stm32f4xx_hal.h"

static void fatal(const char *line)
{
    __disable_irq();
    board_console_write(line, strlen(line));
    for (;;) {
    }
}

void rtos_assert_failed(const char *file, int line)
{
    char buf[96];
    const char *name = strrchr(file, '/');
    (void)snprintf(buf, sizeof buf, "FATAL assert %s:%d\r\n", name != NULL ? name + 1 : file,
                   line);
    fatal(buf);
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    char buf[64];
    (void)snprintf(buf, sizeof buf, "FATAL stack overflow in %s\r\n", name);
    fatal(buf);
}

void vApplicationMallocFailedHook(void)
{
    char buf[64];
    (void)snprintf(buf, sizeof buf, "FATAL heap exhausted, free=%u\r\n",
                   (unsigned)xPortGetFreeHeapSize());
    fatal(buf);
}

/* Every tick: board_micros() must be read at least once per CYCCNT wrap (51 s).
 * LR5: the tick also drives the QP time events (QTimeEvt) of all AOs. */
void vApplicationTickHook(void)
{
    (void)board_micros();
    BaseType_t woken = pdFALSE;
    QTIMEEVT_TICK_FROM_ISR(0U, &woken, (void *)0);
    portYIELD_FROM_ISR(woken);
}
