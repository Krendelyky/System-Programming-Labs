/* HAL-free view of the board: bus implementations for the device drivers. */
#ifndef PLATFORM_H
#define PLATFORM_H

#include "bus.h"

/* Call after the CubeMX peripheral initialisation. */
void platform_init(void);

const i2c_bus_t *platform_i2c(void);
const spi_bus_t *platform_flash_spi(void);
const delay_if_t *platform_delay(void);

#endif /* PLATFORM_H */
