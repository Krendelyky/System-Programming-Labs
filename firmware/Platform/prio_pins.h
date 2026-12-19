/*
 * Priority of the running task on four pins, for the logic analyzer (LR5): the
 * timeline of the active objects, decoded as a parallel bus. PB0 is DBG_MARKER
 * and PB3 is SWO of the ST-Link, so the bits sit on the free PB1, PB2, PB4 and
 * PB5 (docs/pinout.md). The priorities of the AOs are
 * 1..9 and IDLE is 0, so four bits are enough; a larger number is cut to them.
 */
#ifndef PLATFORM_PRIO_PINS_H
#define PLATFORM_PRIO_PINS_H

#include <stdint.h>

#define PRIO_PINS_MASK 0x0036u /* PB1, PB2, PB4, PB5 */

/* The BSRR value that puts prio on the pins: the upper half clears all four,
 * the lower half sets the ones of the bits that are 1. One write, so the pins
 * never show a mix of two priorities longer than the write takes. */
static inline uint32_t prio_pins_bsrr(uint32_t prio)
{
    const uint32_t set = ((prio & 0x1u) << 1) | ((prio & 0x2u) << 1) | ((prio & 0x4u) << 2) |
                         ((prio & 0x8u) << 2);
    return ((uint32_t)PRIO_PINS_MASK << 16) | set;
}

#endif /* PLATFORM_PRIO_PINS_H */
