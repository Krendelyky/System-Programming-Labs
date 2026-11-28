/* printf() goes to the ST-LINK virtual COM port. Overrides the weak _write(). */
#include "board.h"

int _write(int fd, char *ptr, int len);

int _write(int fd, char *ptr, int len)
{
    (void)fd;
    if (HAL_UART_Transmit(BOARD_CONSOLE_UART, (uint8_t *)ptr, (uint16_t)len,
                          HAL_MAX_DELAY) != HAL_OK) {
        return -1;
    }
    return len;
}
