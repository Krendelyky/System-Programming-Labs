/*
 * Console commands that use I2C1 (LR5 step 8): i2c, sccb, bad_addr,
 * cam_clk <n>, cam_exp and the I2C part of selftest. They run where the bus is
 * owned: in the I2cBus AO on the board (i2c_bus_command), directly in the host
 * tests that run no AO. The replies are the ones of LR4.
 */
#ifndef APP_I2C_CMD_H
#define APP_I2C_CMD_H

#include <stdint.h>

#include "bus.h"
#include "selftest.h"

typedef enum {
    I2C_CMD_IDS = 0,  /* i2c: IDs of the GY-89, then the BMP180 calibration */
    I2C_CMD_SCCB,     /* sccb: IDs of the OV7670 */
    I2C_CMD_BAD_ADDR, /* bad_addr: a NACK on purpose */
    I2C_CMD_CAM_CLK,  /* cam_clk <arg>: OV7670 CLKRC, arg 0..63 */
    I2C_CMD_CAM_EXP,  /* cam_exp: exposure and gain */
    I2C_CMD_SELFTEST, /* the I2C part of selftest; counts go to c */
    I2C_CMD_COUNT
} i2c_cmd_op_t;

/* Largest CLKRC divider of cam_clk. */
#define I2C_CMD_CLKRC_MAX 0x3FU

typedef void (*i2c_cmd_print_t)(void *ctx, const char *line);

/** Runs one command on bus (I2C1 with the GY-89 and the OV7670 SCCB); every
 *  reply line, without CR LF, goes to print. c: the self-test counts of
 *  I2C_CMD_SELFTEST, may be NULL for the others. */
void i2c_cmd_run(const i2c_bus_t *bus, i2c_cmd_op_t op, uint8_t arg, selftest_count_t *c,
                 i2c_cmd_print_t print, void *ctx);

#endif /* APP_I2C_CMD_H */
