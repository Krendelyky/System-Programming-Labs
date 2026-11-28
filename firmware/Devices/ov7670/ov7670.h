/*
 * OmniVision OV7670 camera, SCCB control interface only (identification).
 * The sensor answers on SCCB only while XCLK is running.
 */
#ifndef OV7670_H
#define OV7670_H

#include "bus.h"

#define OV7670_SCCB_ADDR 0x21U /* 0x42 write, 0x43 read */
#define OV7670_PID       0x76U

typedef struct {
    const i2c_bus_t *sccb;
    uint8_t pid, ver;
} ov7670_t;

/* Reads PID and VER and checks PID. */
dev_status_t ov7670_init(ov7670_t *dev, const i2c_bus_t *sccb);

/* SCCB read: register address and data are two separate transactions. */
dev_status_t ov7670_read_reg(const ov7670_t *dev, uint8_t reg, uint8_t *value);

#endif /* OV7670_H */
