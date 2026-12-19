#include "aos.h"

#include <stdint.h>

#include "app.h"
#include "board.h"
#include "camera.h"
#include "console.h"
#include "controller.h"
#include "env.h"
#include "heartbeat.h"
#include "i2c_bus.h"
#include "imu.h"
#include "journal_ao.h"
#include "qstat.h"
#include "signals.h"

/* Stack sizes in bytes. uint32_t keeps the 4-byte alignment the port needs
 * without the FreeRTOS StackType_t in App/. First guesses, to be cut down to
 * the high-water marks of `tasks` after the S3 runs. */
#define HEARTBEAT_STACK_BYTES 512U
#define I2C_BUS_STACK_BYTES   2048U /* drivers, HAL I2C, the self-test at start */
#define IMU_STACK_BYTES       1024U
/* The Console runs the console commands for now, with the stack of the LR4
 * console task (3072 B; at most 1152 B used in the LR4 logs of docs/metrics). */
#define CONSOLE_STACK_BYTES 3072U
#define ENV_STACK_BYTES     1024U /* a measurement is three short exchanges */
#if defined(EXP_AO_STACK_OVERFLOW)
/* 9.2: below the 768 bytes measured with tasks: the kernel check must stop it */
#define CONTROLLER_STACK_BYTES 512U
#else
#define CONTROLLER_STACK_BYTES 1536U /* the detectors and the EVT lines run here */
#endif
#define JOURNAL_STACK_BYTES    1536U /* a flash step, journal_init at start */
#define CAMERA_STACK_BYTES     1024U /* the frame read, the capture_done line */

/* Pool of the large events: PRINT, LINE and FLASH_REQ (docs/qp-design.md,
 * pool 3). The start-up without the GY-89 prints its ~17 lines in one burst
 * (no 200 ms waits of the sensors) before the Console, the lowest of them, can
 * run: 12 blocks lost 5 of them on the stand (qstat after S3: 10 used). */
#define LARGE_POOL_LEN 24U
_Static_assert(sizeof(PrintEvt) >= sizeof(board_line_evt_t), "LINE must fit a PRINT block");
_Static_assert(sizeof(PrintEvt) >= sizeof(FlashReqEvt), "FLASH_REQ must fit a PRINT block");

static QF_MPOOL_EL(PrintEvt) large_pool[LARGE_POOL_LEN];

static QSubscrList subscr_sto[MAX_PUB_SIG];

/* Pool 1: requests and replies of I2cBus, the events of the Controller and the
 * records for the Journal; the largest of them sets the block. At most 3 reads
 * and 2 probes of Imu and one exchange of Env in flight, each a request and a
 * reply, the samples, sensor events, button presses and settings that wait in
 * the Controller queue, and the records that wait in the Journal queue. */
typedef union {
    I2cDoneEvt done;
    ImuSampleEvt imu;
    EnvSampleEvt env;
    LightSampleEvt light;
    SensorEvt sensor;
    ConfigEvt config;
    board_button_evt_t button;
    LogReqEvt log;
    IncidentEvt incident;
    I2cCmdEvt i2c_cmd;
    SnapDoneEvt snap;
} SmallEvt;
#if defined(EXP_SMALL_POOL)
static QF_MPOOL_EL(SmallEvt) small_pool[1]; /* 9.3.5: one block */
#else
static QF_MPOOL_EL(SmallEvt) small_pool[32];
#endif
_Static_assert(sizeof(SmallEvt) < sizeof(PrintEvt), "the pools must grow in block size");

static QEvtPtr heartbeat_queue[4];
static uint32_t heartbeat_stack[HEARTBEAT_STACK_BYTES / sizeof(uint32_t)];
/* Requests of Imu (3 reads, 2 probes), Env and Camera, a console command and
 * the PRINT_NEXT of its reply (static, posted without a margin). */
static QEvtPtr i2c_bus_queue[12];
static uint32_t i2c_bus_stack[I2C_BUS_STACK_BYTES / sizeof(uint32_t)];
static QEvtPtr imu_queue[8];
static uint32_t imu_stack[IMU_STACK_BYTES / sizeof(uint32_t)];
/* TICK, READY, one reply, START and RESTART at most. */
static QEvtPtr env_queue[8];
static uint32_t env_stack[ENV_STACK_BYTES / sizeof(uint32_t)];

/* The samples of one 10 ms period, the sensor events, one press, the settings. */
static QEvtPtr controller_queue[16];
static uint32_t controller_stack[CONTROLLER_STACK_BYTES / sizeof(uint32_t)];

/* Records of the Controller and the camera, POLL and RETRY. */
static QEvtPtr journal_queue[16];
static uint32_t journal_stack[JOURNAL_STACK_BYTES / sizeof(uint32_t)];

/* INCIDENTs, the light tick and its reply, the frame start, STORE_DONE. */
static QEvtPtr camera_queue[8];
static uint32_t camera_stack[CAMERA_STACK_BYTES / sizeof(uint32_t)];

/* Lines from the interrupt, PRINTs of every task, TX_DONE and the start; the
 * burst of the start-up as above (qstat after S3: 14 of 16 used). */
static QEvtPtr console_queue[24];
static uint32_t console_stack[CONSOLE_STACK_BYTES / sizeof(uint32_t)];

void aos_start(void)
{
    QF_poolInit(small_pool, sizeof small_pool, sizeof small_pool[0]);
    QActive_psInit(subscr_sto, Q_DIM(subscr_sto));
    QF_poolInit(large_pool, sizeof large_pool, sizeof large_pool[0]);

    I2cBus_ctor(board_i2c_sensors(), app_i2c_startup());
    QActive_setAttr(AO_I2cBus, TASK_NAME_ATTR, "i2cbus");
    QActive_start(AO_I2cBus, I2C_BUS_PRIO, i2c_bus_queue, Q_DIM(i2c_bus_queue), i2c_bus_stack,
                  sizeof i2c_bus_stack, (void *)0);

    Imu_ctor(AO_I2cBus, app_imu_meter());
    QActive_setAttr(AO_Imu, TASK_NAME_ATTR, "imu");
    QActive_start(AO_Imu, IMU_PRIO, imu_queue, Q_DIM(imu_queue), imu_stack, sizeof imu_stack,
                  (void *)0);

    Journal_ctor(app_journal(), app_journal_meter(), app_journal_startup());
    QActive_setAttr(AO_Journal, TASK_NAME_ATTR, "journal");
    QActive_start(AO_Journal, JOURNAL_PRIO, journal_queue, Q_DIM(journal_queue), journal_stack,
                  sizeof journal_stack, (void *)0);

    Env_ctor(AO_I2cBus, app_env_meter());
    QActive_setAttr(AO_Env, TASK_NAME_ATTR, "env");
    QActive_start(AO_Env, ENV_PRIO, env_queue, Q_DIM(env_queue), env_stack, sizeof env_stack,
                  (void *)0);

    Controller_ctor(app_button(), app_controller_out());
    QActive_setAttr(AO_Controller, TASK_NAME_ATTR, "controller");
    QActive_start(AO_Controller, CONTROLLER_PRIO, controller_queue, Q_DIM(controller_queue),
                  controller_stack, sizeof controller_stack, (void *)0);

    Camera_ctor(AO_I2cBus, app_camera_snapshot(), app_camera_meter());
    QActive_setAttr(AO_Camera, TASK_NAME_ATTR, "camera");
    QActive_start(AO_Camera, CAMERA_PRIO, camera_queue, Q_DIM(camera_queue), camera_stack,
                  sizeof camera_stack, (void *)0);

    Heartbeat_ctor(board_status_led());
    QActive_setAttr(AO_Heartbeat, TASK_NAME_ATTR, "heartbeat");
    QActive_start(AO_Heartbeat, HEARTBEAT_PRIO, heartbeat_queue, Q_DIM(heartbeat_queue),
                  heartbeat_stack, sizeof heartbeat_stack, (void *)0);

    Console_ctor();
    QActive_setAttr(AO_Console, TASK_NAME_ATTR, "console");
    QActive_start(AO_Console, CONSOLE_PRIO, console_queue, Q_DIM(console_queue), console_stack,
                  sizeof console_stack, (void *)0);

    /* LR5: what the qstat command reports, after every AO started. */
    qstat_add_queue("i2cbus", AO_I2cBus, Q_DIM(i2c_bus_queue));
    qstat_add_queue("imu", AO_Imu, Q_DIM(imu_queue));
    qstat_add_queue("journal", AO_Journal, Q_DIM(journal_queue));
    qstat_add_queue("env", AO_Env, Q_DIM(env_queue));
    qstat_add_queue("controller", AO_Controller, Q_DIM(controller_queue));
    qstat_add_queue("camera", AO_Camera, Q_DIM(camera_queue));
    qstat_add_queue("heartbeat", AO_Heartbeat, Q_DIM(heartbeat_queue));
    qstat_add_queue("console", AO_Console, Q_DIM(console_queue));
    qstat_add_pool("small", 1U, Q_DIM(small_pool));
    qstat_add_pool("large", 2U, Q_DIM(large_pool));
    qstat_add_defer("console", console_deferred());
    qstat_add_defer("journal", journal_deferred());
}
