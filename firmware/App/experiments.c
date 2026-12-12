/*
 * OS scenarios of LR4 (stage 5). Built only with `make build EXP=<name>`
 * (firmware/Makefile defines EXPERIMENT and EXP_<NAME>); the product build and
 * the host tests see an empty experiments_start().
 */
#include "experiments.h"

#ifdef EXPERIMENT

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "os.h"

static events_t *exp_events;

/* "EXP,<name>,..." in one console write. */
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
    const int m = vsnprintf(&buf[n], sizeof buf - 2U - (size_t)n, fmt, args);
    va_end(args);
    size_t len = (size_t)n + (m < 0 ? 0U : (size_t)m);
    if (len > sizeof buf - 3U) {
        len = sizeof buf - 3U;
    }
    buf[len] = '\r';
    buf[len + 1U] = '\n';
    board_console_write(buf, len + 2U);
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
static void start(void)
{
}

/* ---------------------------------------------------- priority inversion */
#elif defined(EXP_INVERSION_MUTEX) || defined(EXP_INVERSION_SEM)
/*
 * Priority inversion (5.3). Three tasks and one shared resource, every 2 s:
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

static void start(void)
{
    lock_create();
    (void)os_task_create(low_task, "exp_low", INV_STACK_WORDS, INV_LOW_PRIORITY, NULL);
    (void)os_task_create(mid_task, "exp_mid", INV_STACK_WORDS, INV_MID_PRIORITY, NULL);
    (void)os_task_create(high_task, "exp_high", INV_STACK_WORDS, INV_HIGH_PRIORITY, NULL);
}

/* ------------------------------------------------------------ starvation */
#elif defined(EXP_STARVATION)
/*
 * Starvation (5.4). Every 10 s a busy task of priority 5 works 3 s without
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

static void start(void)
{
    (void)os_task_create(hog_task, "exp_hog", STARVE_STACK_WORDS, HOG_PRIORITY, NULL);
    (void)os_task_create(probe_task, "exp_probe", STARVE_STACK_WORDS, PROBE_PRIORITY, NULL);
}

/* ----------------------------------------------------------------- flood */
#elif defined(EXP_FLOOD)
/*
 * Event flood (5.5). Every 5 s a task of priority 4 (above events, 3) pushes 64
 * events at once into the queue of 16 (EVENTS_CAPACITY). The events task cannot
 * drain it in between, so about 48 are dropped and counted (events.dropped, the
 * EVENTS line of stats); the 16 kept are logged normally. Marker: EVENT_LIGHT
 * with value 9999, a ratio a real light event never has.
 */
#define FLOOD_PRIORITY    4U
#define FLOOD_EVERY_MS    5000U
#define FLOOD_BURST       64U
#define FLOOD_MARK        9999
#define FLOOD_STACK_WORDS 384U

static void flood_task(void *arg)
{
    (void)arg;
    os_delay_ms(EXP_START_DELAY_MS);
    os_period_t p;
    os_period_start(&p);
    for (;;) {
        const uint32_t dropped_before = exp_events->dropped;
        uint32_t accepted = 0;
        const uint64_t t = board_micros();
        for (uint32_t i = 0; i < FLOOD_BURST; i++) {
            if (events_push(exp_events, EVENT_LIGHT, board_micros(), FLOOD_MARK)) {
                accepted++;
            }
        }
        exp_line("sent=%lu,accepted=%lu,dropped=%lu,burst_us=%lu,capacity=%lu",
                 (unsigned long)FLOOD_BURST, (unsigned long)accepted,
                 (unsigned long)(exp_events->dropped - dropped_before),
                 (unsigned long)(board_micros() - t), (unsigned long)EVENTS_CAPACITY);
        os_period_wait(&p, FLOOD_EVERY_MS);
    }
}

static void start(void)
{
    (void)os_task_create(flood_task, "exp_flood", FLOOD_STACK_WORDS, FLOOD_PRIORITY, NULL);
}

/* ---------------------------------------------------------- stack, heap */
#elif defined(EXP_STACK_OVERFLOW)
/*
 * Stack overflow (5.6). A task of 256 words (1 KB, room for the EXP line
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

static void start(void)
{
    (void)os_task_create(stack_task, "exp_stack", DEEP_STACK_WORDS, DEEP_PRIORITY, NULL);
}

#elif defined(EXP_HEAP_EXHAUST)
/*
 * Heap exhaustion (5.6). After the start, 1 KB more of the kernel heap every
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

static void start(void)
{
    (void)os_task_create(heap_task, "exp_heap", HEAP_STACK_WORDS, HEAP_PRIORITY, NULL);
}

#else
#error "unknown EXP: see the list in App/experiments.c and docs/rtos-design.md"
#endif

void experiments_start(events_t *events)
{
    exp_events = events;
    exp_line("build");
    start();
}

#else /* !EXPERIMENT */

void experiments_start(events_t *events)
{
    (void)events;
}

#endif
