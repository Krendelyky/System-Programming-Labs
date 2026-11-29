/*
 * OmniVision OV7670 camera: power/reset sequence and SCCB identification.
 * The sensor answers on SCCB only while XCLK is running.
 *
 * SCCB has no repeated START, so every register read is write() then read()
 * with a STOP in between, never write_read() (docs/contracts.md, section 2).
 */
#ifndef OV7670_H
#define OV7670_H

#include "bus.h"

#define OV7670_REG_PID 0x0AU
#define OV7670_REG_VER 0x0BU
#define OV7670_PID     0x76U
#define OV7670_VER     0x73U
#define OV7670_REG_CLKRC 0x11U /* internal clock = XCLK / (CLKRC[5:0] + 1) */

/* Hold times of the hardware reset (datasheet: >= 1 ms low, >= 1 ms before SCCB). */
#define OV7670_RESET_LOW_MS  5U
#define OV7670_RESET_WAIT_MS 10U

typedef struct {
    const i2c_bus_t *bus;
    uint8_t addr;
    uint8_t pid, ver; /* values read during init, also kept on BUS_ERR_ID */
} ov7670_t;

/*
 * Powers the camera up and pulses RESET: PWDN = 0, RESET = 0, wait, RESET = 1,
 * wait until SCCB is usable.
 */
bus_status_t ov7670_hard_reset(const gpio_line_t *reset, const gpio_line_t *pwdn,
                               const sys_clock_t *clk);

/* Reads PID and VER and checks both. */
bus_status_t ov7670_init(ov7670_t *dev, const i2c_bus_t *bus, uint8_t addr7);

/* Reads PID and VER only. Needs dev->bus and dev->addr. */
bus_status_t ov7670_read_id(ov7670_t *dev, uint8_t *pid, uint8_t *ver);

/* One SCCB register read. Needs dev->bus and dev->addr. */
bus_status_t ov7670_read_reg(const ov7670_t *dev, uint8_t reg, uint8_t *value);

/* One SCCB register write (3-phase write: ID, sub-address, data). */
bus_status_t ov7670_write_reg(const ov7670_t *dev, uint8_t reg, uint8_t value);

#endif /* OV7670_H */
