#include "fake_i2c.h"

#include <string.h>

#include "unity.h"

static fake_i2c_device_t *find(fake_i2c_t *fake, uint8_t addr)
{
    for (size_t i = 0; i < fake->device_count; i++) {
        if (fake->devices[i].addr == addr) {
            return &fake->devices[i];
        }
    }
    return NULL;
}

/* Logs a transaction and decides its outcome. */
static fake_i2c_entry_t *begin(fake_i2c_t *fake, fake_i2c_op_t op, uint8_t addr, size_t len)
{
    TEST_ASSERT_TRUE_MESSAGE(fake->count < FAKE_I2C_JOURNAL, "I2C journal overflow");
    TEST_ASSERT_TRUE_MESSAGE(len <= FAKE_I2C_DATA, "I2C transaction too long");

    size_t index = fake->count++;
    fake_i2c_entry_t *e = &fake->journal[index];
    e->op = op;
    e->addr = addr;
    e->len = len;
    if (index == fake->fail_index) {
        e->status = fake->fail_status;
    } else {
        e->status = find(fake, addr) != NULL ? BUS_OK : BUS_ERR_NACK;
    }
    return e;
}

static void copy_out(const fake_i2c_device_t *dev, uint8_t reg, uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (dev->st_auto_increment) {
            size_t step = (reg & 0x80U) != 0U ? i : 0U;
            data[i] = dev->regs[(uint8_t)((reg & 0x7FU) + step)];
        } else {
            data[i] = dev->regs[(uint8_t)(reg + i)];
        }
    }
}

static bus_status_t fake_write(void *ctx, uint8_t addr, const uint8_t *data, size_t len)
{
    fake_i2c_t *fake = ctx;
    fake_i2c_entry_t *e = begin(fake, I2C_OP_WRITE, addr, len);
    memcpy(e->data, data, len);
    if (e->status != BUS_OK) {
        return e->status;
    }
    fake_i2c_device_t *dev = find(fake, addr);
    if (len > 0U) {
        dev->pointer = data[0];
        for (size_t i = 1; i < len; i++) {
            dev->regs[(uint8_t)(data[0] + i - 1U)] = data[i];
        }
    }
    if (fake->on_write != NULL) {
        fake->on_write(fake, dev, data, len);
    }
    return BUS_OK;
}

static bus_status_t fake_read(void *ctx, uint8_t addr, uint8_t *data, size_t len)
{
    fake_i2c_t *fake = ctx;
    fake_i2c_entry_t *e = begin(fake, I2C_OP_READ, addr, len);
    if (e->status != BUS_OK) {
        return e->status;
    }
    const fake_i2c_device_t *dev = find(fake, addr);
    copy_out(dev, dev->pointer, data, len);
    memcpy(e->data, data, len);
    return BUS_OK;
}

static bus_status_t fake_write_read(void *ctx, uint8_t addr, const uint8_t *tx, size_t ntx,
                                    uint8_t *data, size_t len)
{
    fake_i2c_t *fake = ctx;
    TEST_ASSERT_EQUAL_MESSAGE(1, ntx, "only 8-bit register addresses are simulated");
    const uint8_t reg = tx[0];
    fake_i2c_entry_t *e = begin(fake, I2C_OP_WRITE_READ, addr, len);
    e->reg = reg;
    if (e->status != BUS_OK) {
        return e->status;
    }
    copy_out(find(fake, addr), reg, data, len);
    memcpy(e->data, data, len);
    return BUS_OK;
}

void fake_i2c_init(fake_i2c_t *fake)
{
    memset(fake, 0, sizeof *fake);
    fake->bus.ctx = fake;
    fake->bus.write = fake_write;
    fake->bus.read = fake_read;
    fake->bus.write_read = fake_write_read;
    fake->fail_index = SIZE_MAX;
}

fake_i2c_device_t *fake_i2c_add(fake_i2c_t *fake, uint8_t addr)
{
    TEST_ASSERT_TRUE_MESSAGE(fake->device_count < FAKE_I2C_MAX_DEVICES, "too many devices");
    fake_i2c_device_t *dev = &fake->devices[fake->device_count++];
    dev->addr = addr;
    return dev;
}

void fake_i2c_set(fake_i2c_device_t *dev, uint8_t reg, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        dev->regs[(uint8_t)(reg + i)] = data[i];
    }
}

void fake_i2c_fail_at(fake_i2c_t *fake, size_t index, bus_status_t status)
{
    fake->fail_index = index;
    fake->fail_status = status;
}
