/*
 * Signals of the active objects (LR5). One list for the whole product, so a
 * signal number means the same thing in every AO.
 *
 * Published signals (QACTIVE_PUBLISH) come first, below MAX_PUB_SIG: the
 * subscriber table has MAX_PUB_SIG entries. Signals sent directly to one AO
 * (QACTIVE_POST, time events) follow.
 */
#ifndef APP_SIGNALS_H
#define APP_SIGNALS_H

#include "qpc.h"

enum AppSignals {
    /* ---------------------------------------------------------- published */
    MAX_PUB_SIG = Q_USER_SIG,

    /* ------------------------------------------------- posted to one AO */
    HEARTBEAT_TICK_SIG = MAX_PUB_SIG, /* time event of Heartbeat */
    PRINT_SIG,         /* any AO or task -> Console: one line (PrintEvt) */
    LINE_SIG,          /* ISR USART2 -> Console: typed line (board_line_evt_t) */
    TX_DONE_SIG,       /* ISR USART2 -> Console: transmit ring empty, static */
    CONSOLE_START_SIG, /* product set up -> Console: banner, then take lines */
    I2C_REQ_SIG,                      /* client -> I2cBus: I2cReqEvt   */
    I2C_DONE_SIG,                     /* I2cBus -> client: I2cDoneEvt  */
    I2C_RECOVER_SIG,                  /* time event of I2cBus: fault over */
    IMU_START_SIG,                    /* start-up over: Imu may use the bus */
    IMU_TICK_SIG,                     /* time event of Imu: next 10 ms period */
    IMU_RETRY_SIG,                    /* time event of Imu: probe lost devices */
    ENV_START_SIG,                    /* start-up over: Env may use the bus */
    ENV_TICK_SIG,                     /* time event of Env: next measurement */
    ENV_READY_SIG,                    /* time event of Env: the conversion is done */
    ENV_RETRY_SIG,                    /* time event of Env: probe the lost BMP180 */
    ENV_RESTART_SIG,                  /* console -> Env: forget the measurement (static) */

    MAX_SIG
};

#endif /* APP_SIGNALS_H */
