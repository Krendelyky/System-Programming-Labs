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

/* ---------------------------------------------------------------- mutexes */
/** Mutex with priority inheritance (not recursive). */
os_mutex_t os_mutex_create(void);

/** True if taken within timeout_ms. */
bool os_mutex_take(os_mutex_t m, uint32_t timeout_ms);
void os_mutex_give(os_mutex_t m);

/**
 * Binary semaphore, created free. Unlike a mutex it has no priority inheritance:
 * App/ locks with os_mutex_t; this one exists for the priority inversion
 * experiment (stage 5.3), to show what the inheritance prevents.
 */
os_sem_t os_sem_create_binary(void);
bool os_sem_take(os_sem_t s, uint32_t timeout_ms);
void os_sem_give(os_sem_t s);

/* ------------------------------------------------------------------- heap */
/**
 * Bytes from the kernel heap (heap_4), never freed by App/. NULL never returns:
 * an empty heap stops the firmware with "FATAL heap exhausted" (malloc failed
 * hook). For the heap experiment (stage 5.6); the product allocates only tasks,
 * mutexes and queues.
 */
void *os_alloc(size_t size);

/** Free bytes of the kernel heap now. */
size_t os_heap_free(void);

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
