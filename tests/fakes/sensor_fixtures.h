/* Register contents of simulated devices, shared between tests. */
#ifndef SENSOR_FIXTURES_H
#define SENSOR_FIXTURES_H

#include "fake_i2c.h"

/* BMP180 with the calibration and raw values of the datasheet example. */
fake_i2c_device_t *fixture_bmp180(fake_i2c_t *fake);

#endif /* SENSOR_FIXTURES_H */
