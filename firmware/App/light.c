#include "light.h"

#include <stdatomic.h>
#include <string.h>

void light_sensor_init(light_sensor_t *l, const i2c_bus_t *bus, uint8_t addr7)
{
    memset(l, 0, sizeof *l);
    l->cam.bus = bus;
    l->cam.addr = addr7;
}

bool light_sensor_read(light_sensor_t *l)
{
    ov7670_exposure_t e;
    if (ov7670_read_exposure(&l->cam, &e) != BUS_OK) {
        l->errors++;
        return false;
    }
    l->darkness = (uint32_t)e.exposure * ov7670_gain_x16(e.gain);
    /* LR4: read by the detectors in a task of higher priority: the sample first,
     * then the count that tells them it is new. */
    atomic_signal_fence(memory_order_release);
    l->count++;
    return true;
}
