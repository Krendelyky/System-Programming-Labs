#include "bus.h"

const char *dev_status_str(dev_status_t status)
{
    switch (status) {
    case DEV_OK:          return "OK";
    case DEV_ERR_NACK:    return "NACK";
    case DEV_ERR_TIMEOUT: return "TIMEOUT";
    case DEV_ERR_IO:      return "IO";
    case DEV_ERR_ID:      return "BAD_ID";
    case DEV_ERR_ARG:     return "BAD_ARG";
    case DEV_ERR_DATA:    return "BAD_DATA";
    }
    return "UNKNOWN";
}
