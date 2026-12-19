/**
 * @file    os.h
 * @brief   The kernel as App/ sees it (LR4): tasks, delays, queues, mutexes and
 *          notifications, without a single FreeRTOS type.
 *
 * Platform/os_freertos.c implements it on FreeRTOS; tests/fakes/fake_os.c on the
 * host, where nothing blocks: a wait that would block returns at once with
 * "nothing came", so App/ code runs one step at a time in the tests.
 *
 * Rules (docs/contracts.md, section 1):
 *  - Only the C library here; App/ may include it, Devices/ may not.
 *  - Times are in milliseconds. OS_WAIT_FOREVER blocks without a limit; 0 only
 *    looks. A positive time shorter than one tick waits one tick.
 *  - Objects are created once, at start, and never deleted.
 *  - Functions without _from_isr must not be called from an interrupt.
 */
#ifndef PLATFORM_OS_H
#define PLATFORM_OS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bus.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OS_WAIT_FOREVER UINT32_MAX

typedef struct os_task *os_task_t;
typedef struct os_mutex *os_mutex_t;
typedef struct os_queue *os_queue_t;
typedef struct os_sem *os_sem_t;

/* ------------------------------------------------------------------ tasks */
/**
 * New task running fn(arg). priority: 1 (lowest of the product) .. 6, see
 * docs/rtos-design.md; stack in 32-bit words. Stops the firmware (FATAL line)
 * if the heap has no room: there is nothing sensible to do without the task.
 */
os_task_t os_task_create(void (*fn)(void *arg), const char *name, uint32_t stack_words,
                         unsigned priority, void *arg);

/** Blocks the calling task for at least ms. */
void os_delay_ms(uint32_t ms);

/** A fixed period without drift: os_period_wait() returns once per period_ms. */
typedef struct {
    uint32_t last_tick;
} os_period_t;

void os_period_start(os_period_t *p);
void os_period_wait(os_period_t *p, uint32_t period_ms);

/** Kernel time in milliseconds since the scheduler started (tick resolution). */
uint32_t os_now_ms(void);

/**
 * The kernel time as a sys_clock_t (bus.h): now_ms() is os_now_ms(), and
 * delay_ms() blocks the task instead of spinning. Task periods are measured on
 * this clock, so a task woken on a tick never looks "too early".
 */
const sys_clock_t *os_clock(void);

/* -------------------------------------------------------------- critical */
/** Interrupts and switches off; short (microseconds) and may nest. */
void os_critical_enter(void);
void os_critical_exit(void);

/* ------------------------------------------------------------ CPU time */
/**
 * Microseconds of CPU the calling task has had since it was created (kernel
 * run-time stats, DWT based): time while it was preempted is not in it. Before
 * the scheduler starts: board_micros(). For STAT lines.
 */
uint64_t os_task_cpu_us(void);

/** Microseconds of CPU the idle task has had since the start: LOAD is the rest. */
uint64_t os_idle_us(void);

/* ------------------------------------------------------------ diagnostics */
/* Most tasks os_tasks_info() can describe. */
#define OS_MAX_TASKS 16U

typedef struct {
    const char *name;
    uint32_t number;           /* kernel number: the order of creation */
    unsigned priority;         /* now: may be inherited from a mutex waiter */
    char state;                /* R running, Y ready, B blocked, S suspended, D deleted */
    uint64_t cpu_us;           /* CPU time since the task was created */
    uint32_t stack_words;      /* size of its stack */
    uint32_t stack_free_words; /* smallest ever left unused (high water mark) */
} os_task_info_t;

/**
 * All tasks of the kernel, sorted by number (LR4 metrics). Returns how many were
 * written; 0 if max is too small for all of them or the scheduler is not running.
 * One caller at a time (the Console AO, LR5).
 */
size_t os_tasks_info(os_task_info_t *out, size_t max);

/* ------------------------------------------------------------------- heap */
/** Kernel heap (heap_4) in bytes: configured size, free now, smallest ever free. */
size_t os_heap_total(void);
size_t os_heap_free(void);
size_t os_heap_min_free(void);

/* ------------------------------------------------------------------ trace */
#define OS_TRACE_LENGTH 256U

/* One context switch: when (low 32 bits of board_micros()) and which task got
 * the CPU (os_task_info_t.number). */
typedef struct {
    uint32_t t_us;
    uint32_t number;
} os_switch_t;

/* Forgets the old record and records the next OS_TRACE_LENGTH switches. */
void os_trace_start(void);
void os_trace_stop(void);
size_t os_trace_count(void);
os_switch_t os_trace_get(size_t index); /* index < os_trace_count() */

/* Switches to another task since the start of the kernel. */
uint32_t os_switch_count(void);

/* ----------------------------------------------------------- queue fill */
/* LR5 (QSTAT): queues whose deepest fill is kept, the AO queues. */
#define OS_QUEUE_WATCH 12U

/** Starts keeping the deepest fill of queue (a QueueHandle_t); false if the
 *  table is full. Fills before this call are not seen. */
bool os_queue_watch(void *queue);

/** The most items queue has held at once since os_queue_watch(); 0 if it is
 *  not watched. */
uint16_t os_queue_max_used(const void *queue);

/** From traceQUEUE_RECEIVE (FreeRTOSConfig.h), inside the critical section of
 *  the receive, with the count of items still in the queue (the one being
 *  taken included). */
void os_trace_queue_rx(void *queue, uint32_t waiting);

/* ------------------------------------------------------------------- tick */
/* Core cycles spent in the tick interrupt: the kernel's tick handler with the
 * tick hook, without exception entry and the context switch it may ask for. */
typedef struct {
    uint32_t count; /* ticks measured */
    uint32_t min_cycles;
    uint32_t max_cycles;
    uint64_t sum_cycles;
} os_tick_cost_t;

void os_tick_cost_start(void); /* forgets the old figures */
void os_tick_cost_stop(void);
os_tick_cost_t os_tick_cost(void);

/* ---------------------------------------------------------------- mutexes */
/** Mutex with priority inheritance (not recursive). */
os_mutex_t os_mutex_create(void);

/** True if taken within timeout_ms. */
bool os_mutex_take(os_mutex_t m, uint32_t timeout_ms);
void os_mutex_give(os_mutex_t m);

/**
 * Binary semaphore, created free. Unlike a mutex it has no priority inheritance:
 * App/ locks with os_mutex_t; this one exists for the priority inversion
 * experiment, to show what the inheritance prevents.
 */
os_sem_t os_sem_create_binary(void);
bool os_sem_take(os_sem_t s, uint32_t timeout_ms);
void os_sem_give(os_sem_t s);

/* ------------------------------------------------------------------- heap */
/**
 * Bytes from the kernel heap (heap_4), never freed by App/. NULL never returns:
 * an empty heap stops the firmware with "FATAL heap exhausted" (malloc failed
 * hook). For the heap experiment; the product allocates only tasks,
 * mutexes and queues. Free bytes: os_heap_free() above.
 */
void *os_alloc(size_t size);

/* ----------------------------------------------------------------- queues */
/** FIFO of length items of item_size bytes; items are copied in and out. */
os_queue_t os_queue_create(size_t length, size_t item_size);

/** Copies item to the back. False if the queue stayed full for timeout_ms. */
bool os_queue_send(os_queue_t q, const void *item, uint32_t timeout_ms);

/** Takes the front item into item. False if nothing came within timeout_ms. */
bool os_queue_receive(os_queue_t q, void *item, uint32_t timeout_ms);

/** Like os_queue_receive(), but the item stays in the queue. */
bool os_queue_peek(os_queue_t q, void *item, uint32_t timeout_ms);

/** Items waiting now. */
size_t os_queue_waiting(os_queue_t q);

/* ---------------------------------------------------------- notifications */
/** Wakes t if it waits in os_notify_wait(); otherwise the next wait returns at once.
 *  Several notifications before the wait count as one. */
void os_notify(os_task_t t);
void os_notify_from_isr(os_task_t t);

/** Waits for a notification of the calling task. False on timeout. */
bool os_notify_wait(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* PLATFORM_OS_H */
