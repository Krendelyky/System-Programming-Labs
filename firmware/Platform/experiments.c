/*
 * OS scenarios of LR4 and LR5. Built only with `make build EXP=<name>`
 * (firmware/Makefile defines EXPERIMENT and EXP_<NAME>); the product build and
 * the host tests see an empty experiments_start().
 */
#include "experiments.h"

#include "board.h"
#include "os.h"

void exp_block_ms(uint32_t ms)
{
    os_delay_ms(ms);
}

void exp_busy_us(uint32_t us)
{
    const uint64_t start = board_micros();
    while (board_micros() - start < us) {
    }
}

#ifdef EXPERIMENT

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static void (*exp_print)(const char *line);

/* "EXP,<name>,..." as one console line. */
__attribute__((format(printf, 1, 2)))
static void exp_line(const char *fmt, ...)
{
    char buf[128];
    int n = snprintf(buf, sizeof buf, "EXP,%s,", EXPERIMENT);
    if (n < 0 || (size_t)n >= sizeof buf - 2U) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(&buf[n], sizeof buf - 2U - (size_t)n, fmt, args);
    va_end(args);
    if (exp_print != NULL) {
        exp_print(buf); /* LR5: a PRINT event of the Console */
    }
}

/* Keeps the CPU for us microseconds without blocking (work, not waiting). */
__attribute__((unused))
static void busy_us(uint32_t us)
{
    const uint64_t start = board_micros();
    while (board_micros() - start < us) {
    }
}

/* ------------------------------------------------------------------ empty */
#if defined(EXP_EMPTY)
/* Checks the build itself: the product with nothing added but the EXP line. */
static bool start(void)
{
    return false;
}

/* ---------------------------------------------------- priority inversion */
#elif defined(EXP_INVERSION_MUTEX) || defined(EXP_INVERSION_SEM)
/*
 * Priority inversion. Three tasks and one shared resource, every 2 s:
 *   low  (2): takes the lock and works 20 ms with it;
 *   high (5): 2 ms later wants the same lock;
 *   mid  (3): 4 ms later works 100 ms without any lock.
 * With a binary semaphore, mid preempts low while high waits: high waits for
 * low and mid, about 118 ms. With a mutex, low inherits priority 5, mid has to
 * wait, and high waits only for the rest of low's work, about 18 ms. The IMU
 * task (6) adds its 1.8 ms per 10 ms to both.
 */
#define INV_PERIOD_MS       2000U
#define INV_LOW_WORK_US     20000U
#define INV_MID_WORK_US     100000U
#define INV_HIGH_AT_MS      2U
#define INV_MID_AT_MS       4U
#define INV_LOW_PRIORITY    2U
#define INV_MID_PRIORITY    3U
#define INV_HIGH_PRIORITY   5U
#define INV_STACK_WORDS     256U

#if defined(EXP_INVERSION_MUTEX)
#define INV_LOCK "mutex"
static os_mutex_t lock;
static void lock_create(void) { lock = os_mutex_create(); }
static void lock_take(void) { (void)os_mutex_take(lock, OS_WAIT_FOREVER); }
static void lock_give(void) { os_mutex_give(lock); }
#else
#define INV_LOCK "semaphore"
static os_sem_t lock;
static void lock_create(void) { lock = os_sem_create_binary(); }
static void lock_take(void) { (void)os_sem_take(lock, OS_WAIT_FOREVER); }
static void lock_give(void) { os_sem_give(lock); }
#endif

static volatile uint32_t mid_took_us; /* wall time of the last 100 ms of work of mid */

/* Same start for all three, then each its own offset within the period. */
static void begin(os_period_t *p, uint32_t offset_ms)
{
    os_delay_ms(EXP_START_DELAY_MS + offset_ms);
    os_period_start(p);
}

static void low_task(void *arg)
{
    (void)arg;
    os_period_t p;
    begin(&p, 0U);
    for (;;) {
        lock_take();
        busy_us(INV_LOW_WORK_US);
        lock_give();
        os_period_wait(&p, INV_PERIOD_MS);
    }
}

static void mid_task(void *arg)
{
    (void)arg;
    os_period_t p;
    begin(&p, INV_MID_AT_MS);
    for (;;) {
        const uint64_t t = board_micros();
        busy_us(INV_MID_WORK_US);
        mid_took_us = (uint32_t)(board_micros() - t);
        os_period_wait(&p, INV_PERIOD_MS);
    }
}

static void high_task(void *arg)
{
    (void)arg;
    os_period_t p;
    begin(&p, INV_HIGH_AT_MS);
    for (;;) {
        const uint64_t t = board_micros();
        lock_take();
        const uint32_t waited = (uint32_t)(board_micros() - t);
        lock_give();
        exp_line("lock=%s,high_wait_us=%lu,mid_prev_us=%lu", INV_LOCK, (unsigned long)waited,
                 (unsigned long)mid_took_us);
        os_period_wait(&p, INV_PERIOD_MS);
    }
}

static bool start(void)
{
    lock_create();
    (void)os_task_create(low_task, "exp_low", INV_STACK_WORDS, INV_LOW_PRIORITY, NULL);
    (void)os_task_create(mid_task, "exp_mid", INV_STACK_WORDS, INV_MID_PRIORITY, NULL);
    (void)os_task_create(high_task, "exp_high", INV_STACK_WORDS, INV_HIGH_PRIORITY, NULL);
    return false;
}

/* ------------------------------------------------------------ starvation */
#elif defined(EXP_STARVATION)
/*
 * Starvation. Every 10 s a busy task of priority 5 works 3 s without
 * blocking. A probe of priority 2 (as console, logger, recovery) wants to run
 * every 10 ms and reports its worst lateness per round: about 3000 ms, while
 * imu (6) keeps its 10 ms (STAT accel) and the console does not answer.
 */
#define HOG_PRIORITY      5U
#define HOG_EVERY_MS      10000U
#define HOG_WORK_MS       3000U
#define PROBE_PRIORITY    2U
#define PROBE_PERIOD_MS   10U
#define STARVE_STACK_WORDS 256U

static volatile uint32_t probe_late_max_ms; /* reset by the hog each round */

static void hog_task(void *arg)
{
    (void)arg;
    os_delay_ms(EXP_START_DELAY_MS);
    os_period_t p;
    os_period_start(&p);
    for (;;) {
        const uint32_t late = probe_late_max_ms;
        probe_late_max_ms = 0U;
        exp_line("hog=start,probe_late_max_ms=%lu", (unsigned long)late);
        busy_us(HOG_WORK_MS * 1000U);
        exp_line("hog=stop");
        os_period_wait(&p, HOG_EVERY_MS);
    }
}

static void probe_task(void *arg)
{
    (void)arg;
    os_delay_ms(EXP_START_DELAY_MS);
    uint32_t due = os_now_ms() + PROBE_PERIOD_MS;
    for (;;) {
        os_delay_ms(PROBE_PERIOD_MS);
        const uint32_t now = os_now_ms();
        const uint32_t late = now - due;
        if ((int32_t)late > 0 && late > probe_late_max_ms) {
            probe_late_max_ms = late;
        }
        due = now + PROBE_PERIOD_MS;
    }
}

static bool start(void)
{
    (void)os_task_create(hog_task, "exp_hog", STARVE_STACK_WORDS, HOG_PRIORITY, NULL);
    (void)os_task_create(probe_task, "exp_probe", STARVE_STACK_WORDS, PROBE_PRIORITY, NULL);
    return false;
}

/* ---------------------------------------------------------- stack, heap */
#elif defined(EXP_STACK_OVERFLOW)
/*
 * Stack overflow. A task of 256 words (1 KB, room for the EXP line
 * itself) goes one 64 byte frame deeper every 500 ms and prints the depth.
 * Within a few steps the kernel check (configCHECK_FOR_STACK_OVERFLOW 2) stops
 * the firmware: "FATAL stack overflow in exp_stack".
 */
#define DEEP_STACK_WORDS 256U
#define DEEP_FRAME_BYTES 64U
#define DEEP_STEP_MS     500U
#define DEEP_PRIORITY    1U

/* Every frame keeps a filled buffer, and the depth is read after the call, so
 * the compiler can neither drop the buffer nor turn the recursion into a loop. */
static uint32_t dive(uint32_t depth)
{
    volatile uint8_t frame[DEEP_FRAME_BYTES];
    for (size_t i = 0; i < sizeof frame; i++) {
        frame[i] = (uint8_t)depth;
    }
    if (depth == 0U) {
        os_delay_ms(1U); /* a task switch here runs the kernel check */
        return frame[0];
    }
    return dive(depth - 1U) + frame[DEEP_FRAME_BYTES - 1U];
}

static void stack_task(void *arg)
{
    (void)arg;
    os_delay_ms(EXP_START_DELAY_MS);
    for (uint32_t depth = 1U;; depth++) {
        exp_line("depth=%lu,frame_bytes=%lu,stack_bytes=%lu", (unsigned long)depth,
                 (unsigned long)DEEP_FRAME_BYTES, (unsigned long)(DEEP_STACK_WORDS * 4U));
        (void)dive(depth);
        os_delay_ms(DEEP_STEP_MS);
    }
}

static bool start(void)
{
    (void)os_task_create(stack_task, "exp_stack", DEEP_STACK_WORDS, DEEP_PRIORITY, NULL);
    return false;
}

#elif defined(EXP_HEAP_EXHAUST)
/*
 * Heap exhaustion. After the start, 1 KB more of the kernel heap every
 * 500 ms, with the free bytes printed each time. When it runs out the malloc
 * failed hook stops the firmware: "FATAL heap exhausted, free=...". The first
 * line shows what the product left free of configTOTAL_HEAP_SIZE (32 KB).
 */
#define HEAP_STEP_BYTES 1024U
#define HEAP_STEP_MS    500U
#define HEAP_PRIORITY   1U
#define HEAP_STACK_WORDS 256U

static void heap_task(void *arg)
{
    (void)arg;
    os_delay_ms(EXP_START_DELAY_MS);
    for (uint32_t taken = 0;; taken += HEAP_STEP_BYTES) {
        exp_line("taken=%lu,free=%lu", (unsigned long)taken, (unsigned long)os_heap_free());
        volatile uint8_t *p = os_alloc(HEAP_STEP_BYTES);
        p[0] = 1U; /* NULL never comes back: the hook stops first */
        os_delay_ms(HEAP_STEP_MS);
    }
}

static bool start(void)
{
    (void)os_task_create(heap_task, "exp_heap", HEAP_STACK_WORDS, HEAP_PRIORITY, NULL);
    return false;
}

/* ------------------------------------------- LR5 9.3.1: mutex vs owner */
#elif defined(EXP_BUS_MUTEX) || defined(EXP_BUS_MUTEX_HOG) || defined(EXP_BUS_OWNER_HOG)
/*
 * LR5, methodology 9.3.1: the I2C bus under a mutex, as in LR4, against the
 * owner AO I2cBus of the product.
 *
 * bus_mutex: Imu, Env and Camera do not start (experiments_start() says so);
 * two tasks use I2C1 directly under one mutex instead:
 *   sensor (8, as Imu): every 10 ms reads the accelerometer and the gyro and
 *     measures how long it waited for the mutex, its lateness on the 10 ms
 *     grid and the periods it came a whole period late (missed);
 *   logger (2): once a second a whole BMP180 measurement (about 30 ms of
 *     conversions with 8 samples) and keeps the mutex all the time, as the
 *     logger of LR4 kept the flash until its write was over.
 * One line a second: EXP,bus_mutex,wait_max_us=..,jit_max_us=..,missed=..,
 * reads=..,hold_max_us=.. (wait, lateness and missed periods of the sensor,
 * its good reads, the longest time the logger kept the mutex)
 *
 * bus_mutex_hog adds the priority inversion of 9.2: a task of priority 5
 * between the two works 200 ms of every 2 s without blocking.
 * bus_owner_hog is the product as it is (Imu, Env through I2cBus) with the
 * same hog: compare STAT accel and i2c_wait with bus_mutex_hog.
 */
/* Plain register exchanges, as the drivers do them (Platform/ does not see
 * Devices/; only the bus time matters here, not the values). */
#define LSM303D_CTRL1 0x20U
#define LSM303D_CTRL2 0x21U
#define LSM303D_STATUS_A 0x27U
#define L3GD20_CTRL1  0x20U
#define L3GD20_CTRL4  0x23U
#define L3GD20_OUT_X_L 0x28U
#define I2C_AUTO_INC  0x80U
#define BMP180_CTRL_MEAS 0xF4U
#define BMP180_OUT_MSB   0xF6U
#define BMP180_CMD_TEMP  0x2EU
#define BMP180_CMD_PRESS_OSS3 0xF4U /* 0x34 | 3 << 6: 8 samples, as Env */
#define BMP180_TEMP_MS   5U
#define BMP180_PRESS_MS  26U

#define BUS_HOG_PRIORITY   5U
#define BUS_HOG_EVERY_MS   2000U
#define BUS_HOG_WORK_US    200000U
#define BUS_STACK_WORDS    384U

__attribute__((unused)) /* bus_mutex has no hog */
static void hog_task(void *arg)
{
    (void)arg;
    os_delay_ms(EXP_START_DELAY_MS);
    exp_line("hog=on,priority=%u,work_ms=%lu,every_ms=%lu", BUS_HOG_PRIORITY,
             (unsigned long)(BUS_HOG_WORK_US / 1000U), (unsigned long)BUS_HOG_EVERY_MS);
    os_period_t p;
    os_period_start(&p);
    for (;;) {
        busy_us(BUS_HOG_WORK_US);
        os_period_wait(&p, BUS_HOG_EVERY_MS);
    }
}

#if defined(EXP_BUS_OWNER_HOG)
static bool start(void)
{
    (void)os_task_create(hog_task, "exp_hog", BUS_STACK_WORDS, BUS_HOG_PRIORITY, NULL);
    return false; /* the product keeps its sensors */
}
#else
#define BUS_SENSOR_PRIORITY 8U
#define BUS_LOGGER_PRIORITY 2U
#define BUS_SENSOR_PERIOD_US 10000U
#define BUS_LOGGER_PERIOD_MS 1000U
#define BUS_REPORT_PERIODS   100U

static os_mutex_t bus;
static volatile uint32_t logger_hold_max_us; /* reset by the sensor at each report */

static void bus_take(void)
{
    (void)os_mutex_take(bus, OS_WAIT_FOREVER);
}

static void bus_give(void)
{
    os_mutex_give(bus);
}

static void sensor_task(void *arg)
{
    (void)arg;
    const i2c_bus_t *i2c = board_i2c_sensors();
    os_delay_ms(EXP_START_DELAY_MS);
    bus_take(); /* the configuration of the drivers: 100 Hz, +-8 g, +-500 dps */
    (void)i2c_write_reg(i2c, BOARD_ADDR_LSM303D, LSM303D_CTRL2, 0x18U);
    (void)i2c_write_reg(i2c, BOARD_ADDR_LSM303D, LSM303D_CTRL1, 0x6FU);
    (void)i2c_write_reg(i2c, BOARD_ADDR_L3GD20, L3GD20_CTRL4, 0x90U);
    (void)i2c_write_reg(i2c, BOARD_ADDR_L3GD20, L3GD20_CTRL1, 0x0FU);
    bus_give();
    uint32_t wait_max = 0U, jit_max = 0U, missed = 0U, reads = 0U, periods = 0U;
    os_period_t p;
    os_period_start(&p);
    uint64_t due = board_micros();
    for (;;) {
        os_period_wait(&p, BUS_SENSOR_PERIOD_US / 1000U);
        due += BUS_SENSOR_PERIOD_US;
        const uint64_t now = board_micros();
        const uint32_t late = now > due ? (uint32_t)(now - due) : 0U;
        if (late > jit_max) {
            jit_max = late;
        }
        if (late >= BUS_SENSOR_PERIOD_US) {
            missed++;
        }
        bus_take();
        const uint32_t waited = (uint32_t)(board_micros() - now);
        uint8_t raw[7];
        if (i2c_read_regs(i2c, BOARD_ADDR_LSM303D, LSM303D_STATUS_A | I2C_AUTO_INC, raw, 7) ==
                BUS_OK &&
            i2c_read_regs(i2c, BOARD_ADDR_L3GD20, L3GD20_OUT_X_L | I2C_AUTO_INC, raw, 6) ==
                BUS_OK) {
            reads++;
        }
        bus_give();
        if (waited > wait_max) {
            wait_max = waited;
        }
        if (++periods == BUS_REPORT_PERIODS) {
            /* short keys: the Console cuts a PRINT at 96 characters */
            exp_line("wait_max_us=%lu,jit_max_us=%lu,missed=%lu,reads=%lu,hold_max_us=%lu",
                     (unsigned long)wait_max, (unsigned long)jit_max, (unsigned long)missed,
                     (unsigned long)reads, (unsigned long)logger_hold_max_us);
            wait_max = jit_max = missed = reads = periods = 0U;
            logger_hold_max_us = 0U;
        }
    }
}

static void logger_task(void *arg)
{
    (void)arg;
    const i2c_bus_t *i2c = board_i2c_sensors();
    os_delay_ms(EXP_START_DELAY_MS + 3U);
    os_period_t p;
    os_period_start(&p);
    for (;;) {
        uint8_t raw[3];
        bus_take();
        const uint64_t t = board_micros();
        /* the temperature, then the pressure with 8 samples, waiting for each
         * conversion with the mutex held (bmp180_measure() of LR3 and LR4) */
        (void)i2c_write_reg(i2c, BOARD_ADDR_BMP180, BMP180_CTRL_MEAS, BMP180_CMD_TEMP);
        os_delay_ms(BMP180_TEMP_MS);
        (void)i2c_read_regs(i2c, BOARD_ADDR_BMP180, BMP180_OUT_MSB, raw, 2);
        (void)i2c_write_reg(i2c, BOARD_ADDR_BMP180, BMP180_CTRL_MEAS, BMP180_CMD_PRESS_OSS3);
        os_delay_ms(BMP180_PRESS_MS);
        (void)i2c_read_regs(i2c, BOARD_ADDR_BMP180, BMP180_OUT_MSB, raw, 3);
        const uint32_t held = (uint32_t)(board_micros() - t);
        bus_give();
        if (held > logger_hold_max_us) {
            logger_hold_max_us = held;
        }
        os_period_wait(&p, BUS_LOGGER_PERIOD_MS);
    }
}

static bool start(void)
{
    bus = os_mutex_create();
    (void)os_task_create(sensor_task, "exp_sensor", BUS_STACK_WORDS, BUS_SENSOR_PRIORITY, NULL);
    (void)os_task_create(logger_task, "exp_logger", BUS_STACK_WORDS, BUS_LOGGER_PRIORITY, NULL);
#if defined(EXP_BUS_MUTEX_HOG)
    (void)os_task_create(hog_task, "exp_hog", BUS_STACK_WORDS, BUS_HOG_PRIORITY, NULL);
#endif
    return true; /* Imu, Env and Camera stay off the bus */
}
#endif

/* ------------------------------------------ LR5 9.3.2-9.3.7: inside AOs */
#elif defined(EXP_BLOCK_JOURNAL) || defined(EXP_BLOCK_BUS) || defined(EXP_LONG_STEP) ||       \
    defined(EXP_ISR_NO_MARGIN) || defined(EXP_SMALL_POOL) || defined(EXP_SHORT_TIMEOUT) ||      \
    defined(EXP_SENSOR_FAULT) || defined(EXP_AO_STACK_OVERFLOW) || defined(EXP_AO_STARVE)
/*
 * These change an AO itself (the EXP_ blocks in App/ and Platform/board.c):
 *   block_journal (9.3.2): the Journal waits for the flash in its handler,
 *     exp_block_ms(1) in a loop, instead of a POLL time event;
 *   block_bus (9.3.2): I2cBus waits 5 ms in the handler of every ACCEL read;
 *   long_step (9.3.3): 30 ms of work in every 10th IMU_SAMPLE step of the Controller;
 *   isr_no_margin (9.3.4): the console interrupt posts LINE without a margin;
 *   small_pool (9.3.5): the pool of the small events has 1 block;
 *   short_timeout (9.3.6): the Camera gives up a frame after 60 ms and leaves
 *     the VSYNC interrupt on, so a frame start comes late, in idle;
 *   sensor_fault (9.3.7): the LSM303D does not answer from 20 s to 40 s;
 *   ao_stack_overflow (9.2): the Controller gets 512 bytes of stack (768 used);
 *   ao_starve (9.2): Imu (8) posts itself an event after every step for 3 s
 *     of every 10 s, its task never blocks.
 * Nothing to start here.
 */
static bool start(void)
{
    return false;
}

#else
#error "unknown EXP: see the list in Platform/experiments.c and docs/rtos-design.md"
#endif

bool experiments_start(void (*print)(const char *line))
{
    exp_print = print;
    exp_line("build");
    return start();
}

#else /* !EXPERIMENT */

bool experiments_start(void (*print)(const char *line))
{
    (void)print;
    return false;
}

#endif
