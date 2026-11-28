#include "ov7670.h"

#define REG_PID 0x0AU
#define REG_VER 0x0BU

dev_status_t ov7670_read_reg(const ov7670_t *dev, uint8_t reg, uint8_t *value)
{
    if (dev == NULL || value == NULL) {
        return DEV_ERR_ARG;
    }
    /* SCCB has no repeated START, so a STOP separates the two phases. */
    dev_status_t st = dev->sccb->write(dev->sccb->ctx, OV7670_SCCB_ADDR, &reg, 1);
    if (st != DEV_OK) {
        return st;
    }
    return dev->sccb->read(dev->sccb->ctx, OV7670_SCCB_ADDR, value, 1);
}

dev_status_t ov7670_init(ov7670_t *dev, const i2c_bus_t *sccb)
{
    if (dev == NULL || sccb == NULL) {
        return DEV_ERR_ARG;
    }
    dev->sccb = sccb;
    dev->pid = 0;
    dev->ver = 0;

    dev_status_t st = ov7670_read_reg(dev, REG_PID, &dev->pid);
    if (st != DEV_OK) {
        return st;
    }
    st = ov7670_read_reg(dev, REG_VER, &dev->ver);
    if (st != DEV_OK) {
        return st;
    }
    return dev->pid == OV7670_PID ? DEV_OK : DEV_ERR_ID;
}
