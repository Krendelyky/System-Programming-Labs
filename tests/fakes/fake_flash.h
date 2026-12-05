/*
 * Model of the W25Q32 behind spi_dev_t: memory, write enable latch, busy time
 * and the NOR rules (program only clears bits, erase sets a sector to 0xFF).
 * Memory survives fake_flash_power_cycle(), like the chip.
 */
#ifndef FAKE_FLASH_H
#define FAKE_FLASH_H

#include <stdbool.h>

#include "bus.h"

#define FAKE_FLASH_SIZE (4UL * 1024UL * 1024UL)

typedef struct {
    spi_dev_t dev;
    bool wel;
    unsigned busy_polls; /* status reads that answer busy after erase / program */
    unsigned busy_left;
    unsigned erases, programs;
    long ops_until_failure; /* < 0: never; 0: every transaction fails with IO */
    unsigned violations;    /* commands sent while busy or without WEL */
} fake_flash_t;

/* A blank chip (all 0xFF). There is one memory array: one chip at a time. */
void fake_flash_init(fake_flash_t *f);

/* Power off and on: the memory stays, the volatile state is lost. */
void fake_flash_power_cycle(fake_flash_t *f);

uint8_t *fake_flash_memory(void);

#endif /* FAKE_FLASH_H */
