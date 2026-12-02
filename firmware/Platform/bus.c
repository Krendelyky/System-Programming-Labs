/*
 * HAL-free part of the bus contract. Kept apart from bus_hal.c so that the
 * host tests link the same status names the firmware prints.
 */
#include "bus.h"

const char *bus_status_str(bus_status_t st)
{
    switch (st) {
    case BUS_OK:          return "OK";
    case BUS_ERR_NACK:    return "NACK";
    case BUS_ERR_TIMEOUT: return "TIMEOUT";
    case BUS_ERR_BUSY:    return "BUSY";
    case BUS_ERR_PARAM:   return "PARAM";
    case BUS_ERR_IO:      return "IO";
    case BUS_ERR_ID:      return "ID";
    case BUS_ERR_DATA:    return "DATA";
    }
    return "IO"; /* out-of-range value: report it as a generic failure */
}
