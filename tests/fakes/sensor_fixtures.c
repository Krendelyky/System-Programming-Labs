#include "sensor_fixtures.h"

#include "bmp180.h"
#include "board.h"

/* Publishes UT = 27898 or UP = 23843 (oss 0) after a conversion command. */
static void bmp180_on_write(fake_i2c_t *fake, fake_i2c_device_t *dev, const uint8_t *data,
                            size_t len)
{
    (void)fake;
    static const uint8_t ut[] = { 0x6C, 0xFA, 0x00 };
    static const uint8_t up[] = { 0x5D, 0x23, 0x00 };
    if (dev->addr != BOARD_ADDR_BMP180 || len != 2U || data[0] != 0xF4) {
        return;
    }
    fake_i2c_set(dev, 0xF6, data[1] == 0x2E ? ut : up, 3);
}

fake_i2c_device_t *fixture_bmp180(fake_i2c_t *fake)
{
    /* AC1..MD, big-endian, BST-BMP180-DS000 figure 4. */
    static const int32_t words[] = { 408,   -72,  -14383, 32741, 32757, 23153,
                                     6190,  4,    -32768, -8711, 2868 };
    fake_i2c_device_t *dev = fake_i2c_add(fake, BOARD_ADDR_BMP180);
    dev->regs[BMP180_REG_ID] = BMP180_CHIP_ID;
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        uint16_t w = (uint16_t)words[i];
        dev->regs[0xAA + 2 * i] = (uint8_t)(w >> 8);
        dev->regs[0xAB + 2 * i] = (uint8_t)w;
    }
    fake->on_write = bmp180_on_write;
    return dev;
}
