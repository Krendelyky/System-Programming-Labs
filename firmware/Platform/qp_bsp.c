/*
 * Callbacks that QP/C needs from the board (LR5). QP/C runs on the FreeRTOS
 * kernel: QF_run() calls QF_onStartup() and then vTaskStartScheduler().
 */
#include <stdio.h>
#include <string.h>

#include "qpc.h"

#include "board.h"
#include "stm32f4xx_hal.h"

/* The interrupts that post events (console RX, button) are set up in
 * board_init() at NVIC priority 5..15, the range FreeRTOS allows for FromISR
 * calls; nothing is left to do here. */
void QF_onStartup(void)
{
}

void QF_onCleanup(void)
{
}

/*
 * A broken QP contract: a full queue, an empty pool, a time event armed twice.
 * One FATAL line with the module and the number goes to the console, then the
 * MCU restarts (the lab asks for a restart, LR4 FATAL lines stopped instead).
 */
Q_NORETURN Q_onError(char const * const module, int_t const id)
{
    __disable_irq();
    char buf[64];
    (void)snprintf(buf, sizeof buf, "FATAL qp %s:%d\r\n", module, (int)id);
    board_console_write(buf, strlen(buf));
    NVIC_SystemReset();
    for (;;) {
    }
}
