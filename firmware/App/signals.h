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

#include <stdbool.h>
#include <stdint.h>

#include "bmp180.h"
#include "config.h"
#include "events.h"
#include "qpc.h"
#include "vec3.h"

enum AppSignals {
    /* ---------------------------------------------------------- published */
    IMU_SAMPLE_SIG = Q_USER_SIG, /* Imu -> Controller: ImuSampleEvt */
    ENV_SAMPLE_SIG,              /* Env -> Controller: EnvSampleEvt */
    LIGHT_SAMPLE_SIG,            /* Camera -> Controller: LightSampleEvt */
    SENSOR_LOST_SIG,             /* Imu, Env -> Controller: SensorEvt */
    SENSOR_BACK_SIG,             /* Imu, Env -> Controller: SensorEvt */
    INCIDENT_SIG,                /* Controller -> Camera, Journal: IncidentEvt */
    MAX_PUB_SIG,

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
    IMU_SPIN_SIG,                     /* Imu -> Imu: experiment ao_starve only (static) */
    ENV_START_SIG,                    /* start-up over: Env may use the bus */
    ENV_TICK_SIG,                     /* time event of Env: next measurement */
    ENV_READY_SIG,                    /* time event of Env: the conversion is done */
    ENV_RETRY_SIG,                    /* time event of Env: probe the lost BMP180 */
    ENV_RESTART_SIG,                  /* console -> Env: forget the measurement (static) */
    CONTROLLER_BOOT_SIG,              /* time event of Controller: every AO runs, start */
    I2C_START_SIG,                    /* Controller -> I2cBus: the start-up (StartEvt) */
    I2C_READY_SIG,                    /* I2cBus -> Controller: done (ReadyEvt) */
    JOURNAL_START_SIG,                /* Controller -> Journal: the start-up (StartEvt) */
    JOURNAL_READY_SIG,                /* Journal -> Controller: done (ReadyEvt) */
    CAMERA_START_SIG,                 /* start-up over: Camera may use the bus (static) */
    CAMERA_LIGHT_SIG,                 /* time event of Camera: next light sample */
    CAMERA_FRAME_SIG,                 /* ISR VSYNC -> Camera: a frame starts (static) */
    CAMERA_TIMEOUT_SIG,               /* time event of Camera: no frame came */
    STORE_DONE_SIG,                   /* Journal -> Camera: the frame is written (static) */
    CONFIG_SIG,                       /* console -> Controller: ConfigEvt */
    BUTTON_SIG,                       /* ISR EXTI15_10 -> Controller: board_button_evt_t */
    LOG_REQ_SIG,                      /* product -> Journal: LogReqEvt */
    JOURNAL_POLL_SIG,                 /* time event of Journal: poll the running flash step */
    JOURNAL_RETRY_SIG,                /* time event of Journal: the flash failed, go on */
    FLASH_REQ_SIG,                    /* console -> Journal: FlashReqEvt */
    PRINT_NEXT_SIG,                   /* Console -> Journal: a line is out, send the next (static) */
    JOURNAL_RESEND_SIG,               /* time event of Journal: a line found no room, again */
    I2C_CMD_SIG,                      /* console -> I2cBus: I2cCmdEvt */
    I2C_RESEND_SIG,                   /* time event of I2cBus: a reply line found no room, again */
    CAMERA_SNAP_SIG,                  /* console -> Camera: the snap command (static) */
    SNAP_DONE_SIG,                    /* Camera -> Console: the frame of snap (SnapDoneEvt) */

    MAX_SIG
};

/* Which readings an ImuSampleEvt carries. */
#define IMU_HAS_ACCEL 0x01U
#define IMU_HAS_GYRO  0x02U
#define IMU_HAS_MAG   0x04U

/* One 10 ms period of Imu: the new readings of it. Published once per period
 * that brought at least one. */
typedef struct {
    QEvt super;
    uint64_t t_us;  /* start of the period */
    vec3_t accel_mg, rate_mdps, mag_mgauss;
    uint8_t have;   /* IMU_HAS_* of the readings that are new */
} ImuSampleEvt;

/* One finished measurement of the BMP180. */
typedef struct {
    QEvt super;
    uint64_t t_us;
    bmp180_data_t air;
} EnvSampleEvt;

/* The brightness the camera reported (exposure x gain: darkness). */
typedef struct {
    QEvt super;
    uint64_t t_us;
    uint32_t darkness;
} LightSampleEvt;

/* INCIDENT: an event the detectors raised (and a sensor lost or back): the
 * Journal records it, the Camera takes the picture of an incident. */
typedef struct {
    QEvt super;
    event_t event;
} IncidentEvt;

/* SENSOR_LOST and SENSOR_BACK: a device given up, or answering again. */
typedef struct {
    QEvt super;
    uint64_t t_us;
    uint8_t addr7;
} SensorEvt;

/* The settings for the Controller after a change by the console (CONFIG;
 * restart: forget the detectors). */
typedef struct {
    QEvt super;
    config_t cfg;
    bool restart;
} ConfigEvt;

/* The start-up of an owner of a bus (I2C_START, JOURNAL_START). */
typedef struct {
    QEvt super;
    QActive *reply_to;
} StartEvt;

/* Its result (I2C_READY, JOURNAL_READY): the self-test checks that passed and
 * failed; the Journal adds the boot number and the stored settings. */
typedef struct {
    QEvt super;
    uint16_t pass, fail;
    uint32_t boot;
    config_t cfg;
} ReadyEvt;

#endif /* APP_SIGNALS_H */
