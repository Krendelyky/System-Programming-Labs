/*
 * Host implementation of Platform/os.h (LR4). One thread, so nothing ever
 * blocks: a wait that would block returns at once ("timed out"), a delay only
 * moves the fake board clock on. Queues, mutexes and notifications keep real
 * state, so tests can see what App/ put where.
 */
#ifndef FAKE_OS_H
#define FAKE_OS_H

#include "os.h"

#define FAKE_OS_TASKS       16
#define FAKE_OS_MUTEXES     32
#define FAKE_OS_QUEUES      32
#define FAKE_OS_QUEUE_BYTES 1024
#define FAKE_OS_HEAP        4096 /* os_alloc() arena, emptied by fake_os_reset() */

struct os_task {
    void (*fn)(void *arg);
    const char *name;
    uint32_t stack_words;
    unsigned priority;
    void *arg;
    unsigned notified; /* pending notifications (os_notify) */
    uint64_t cpu_us;   /* reported by os_tasks_info(), set by the test */
    uint32_t stack_free_words; /* likewise */
};

struct os_mutex {
    bool taken;
    unsigned takes, refused; /* successful takes, takes that would have blocked */
};

struct os_sem {
    bool taken;
};

struct os_queue {
    uint8_t buf[FAKE_OS_QUEUE_BYTES];
    size_t length, item_size, head, count;
};

extern struct os_task fake_os_tasks[FAKE_OS_TASKS];
extern size_t fake_os_task_count;
extern int fake_os_critical_depth; /* os_critical_enter() minus os_critical_exit() */
extern unsigned fake_os_criticals; /* critical sections entered */

/* The task whose os_notify_wait() is being asked; NULL: nobody waits. */
extern os_task_t fake_os_current;

/* What os_heap_total / free / min_free() return; reset to 32 KB, all free. */
extern size_t fake_os_heap_total, fake_os_heap_free, fake_os_heap_min_free;

/* The switches os_trace_get() returns, and how many; reset to none. */
extern os_switch_t fake_os_trace[OS_TRACE_LENGTH];
extern size_t fake_os_trace_len;
extern uint32_t fake_os_switches; /* os_switch_count() */

/* What os_tick_cost() returns; reset to nothing measured. */
extern os_tick_cost_t fake_os_tick_cost;

/* Called by os_notify() after counting it, as a higher priority task that the
 * notification wakes would run at once. NULL (reset): nothing runs. */
extern void (*fake_os_on_notify)(os_task_t t);

/* The task created with this name, or NULL. */
os_task_t fake_os_task(const char *name);

/* Forgets the tasks, the critical depth and fake_os_current; mutexes and
 * queues keep their state. fake_board_reset() calls it. */
/* What os_idle_us() returns; os_task_cpu_us() is board_micros(). */
extern uint64_t fake_os_idle_us;

void fake_os_reset(void);

#endif /* FAKE_OS_H */
