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

/* Automatic exposure (AEC) and gain (AGC) results, written by the sensor. */
#define OV7670_REG_GAIN  0x00U /* gain bits 7:0                        */
#define OV7670_REG_VREF  0x03U /* bits 7:6 = gain bits 9:8             */
#define OV7670_REG_COM1  0x04U /* bits 1:0 = exposure bits 1:0         */
#define OV7670_REG_AECHH 0x07U /* bits 5:0 = exposure bits 15:10       */
#define OV7670_REG_AECH  0x10U /* exposure bits 9:2                    */

/* Exposure and gain chosen by the sensor for the current scene. */
typedef struct {
    uint16_t exposure; /* in row periods, 16 bits from AECHH:AECH:COM1 */
    uint16_t gain;     /* raw 10-bit gain code from VREF:GAIN          */
} ov7670_exposure_t;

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

/*
 * Reads the exposure and gain the automatic control settled on (5 registers).
 * Darker scene -> longer exposure and more gain, so exposure x gain is
 * inversely proportional to the light (FR-08).
 */
bus_status_t ov7670_read_exposure(const ov7670_t *dev, ov7670_exposure_t *e);

/*
 * Linear gain of a raw gain code in 1/16 steps: bits 3:0 add 1/16 each, every
 * set bit of 9:4 doubles (datasheet, register GAIN). 0x000 -> 16 (x1),
 * 0x3FF -> 31 * 64 = 1984 (x124).
 */
uint32_t ov7670_gain_x16(uint16_t gain);

#endif /* OV7670_H */
