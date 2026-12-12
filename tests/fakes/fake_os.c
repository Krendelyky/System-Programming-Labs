#include "fake_os.h"

#include <string.h>

#include "fake_board.h"
#include "unity.h"

struct os_task fake_os_tasks[FAKE_OS_TASKS];
size_t fake_os_task_count;
int fake_os_critical_depth;
unsigned fake_os_criticals;
os_task_t fake_os_current;
os_switch_t fake_os_trace[OS_TRACE_LENGTH];
size_t fake_os_trace_len;
os_tick_cost_t fake_os_tick_cost;
uint32_t fake_os_switches;
void (*fake_os_on_notify)(os_task_t t);
size_t fake_os_heap_total, fake_os_heap_free, fake_os_heap_min_free;

static struct os_mutex mutexes[FAKE_OS_MUTEXES];
static size_t mutex_count;
static struct os_queue queues[FAKE_OS_QUEUES];
static size_t queue_count;
/* os_alloc(): a fixed arena, so a test sees the same exhaustion as the board. */
static unsigned char heap[FAKE_OS_HEAP];
static size_t heap_used;

void fake_os_reset(void)
{
    memset(fake_os_tasks, 0, sizeof fake_os_tasks);
    fake_os_task_count = 0;
    heap_used = 0;
    fake_os_critical_depth = 0;
    fake_os_criticals = 0;
    fake_os_current = NULL;
    fake_os_trace_len = 0;
    fake_os_tick_cost = (os_tick_cost_t){ 0 };
    fake_os_switches = 0;
    fake_os_on_notify = NULL;
    fake_os_heap_total = fake_os_heap_free = fake_os_heap_min_free = 32U * 1024U;
    fake_os_idle_us = 0;
}

os_task_t fake_os_task(const char *name)
{
    for (size_t i = 0; i < fake_os_task_count; i++) {
        if (strcmp(fake_os_tasks[i].name, name) == 0) {
            return &fake_os_tasks[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ tasks */
os_task_t os_task_create(void (*fn)(void *arg), const char *name, uint32_t stack_words,
                         unsigned priority, void *arg)
{
    TEST_ASSERT_TRUE_MESSAGE(fake_os_task_count < FAKE_OS_TASKS, "fake_os: too many tasks");
    struct os_task *t = &fake_os_tasks[fake_os_task_count++];
    *t = (struct os_task){ .fn = fn, .name = name, .stack_words = stack_words,
                           .priority = priority, .arg = arg };
    return t;
}

size_t os_tasks_info(os_task_info_t *out, size_t max)
{
    if (fake_os_task_count > max) {
        return 0;
    }
    for (size_t i = 0; i < fake_os_task_count; i++) {
        const struct os_task *t = &fake_os_tasks[i];
        out[i] = (os_task_info_t){
            .name = t->name, .number = (uint32_t)i + 1U, .priority = t->priority,
            .state = 'B', .cpu_us = t->cpu_us, .stack_words = t->stack_words,
            .stack_free_words = t->stack_free_words,
        };
    }
    return fake_os_task_count;
}

size_t os_heap_total(void)
{
    return fake_os_heap_total;
}

size_t os_heap_free(void)
{
    return fake_os_heap_free;
}

size_t os_heap_min_free(void)
{
    return fake_os_heap_min_free;
}

void os_trace_start(void)
{
}

void os_trace_stop(void)
{
}

size_t os_trace_count(void)
{
    return fake_os_trace_len;
}

os_switch_t os_trace_get(size_t index)
{
    return fake_os_trace[index];
}

uint32_t os_switch_count(void)
{
    return fake_os_switches;
}

void os_tick_cost_start(void)
{
}

void os_tick_cost_stop(void)
{
}

os_tick_cost_t os_tick_cost(void)
{
    return fake_os_tick_cost;
}

/* The board clock may not have been reset by a test that does not need it. */
static fake_clock_t *fake_time(void)
{
    if (fake_board_clock.clock.now_ms == NULL) {
        fake_clock_init(&fake_board_clock);
    }
    return &fake_board_clock;
}

void os_delay_ms(uint32_t ms)
{
    fake_time()->clock.delay_ms(fake_time()->clock.ctx, ms);
}

void os_period_start(os_period_t *p)
{
    p->last_tick = fake_time()->now_ms;
}

void os_period_wait(os_period_t *p, uint32_t period_ms)
{
    p->last_tick += period_ms;
    if ((int32_t)(p->last_tick - fake_time()->now_ms) > 0) {
        fake_time()->now_ms = p->last_tick;
    }
}

uint32_t os_now_ms(void)
{
    return fake_time()->now_ms;
}

const sys_clock_t *os_clock(void)
{
    return &fake_time()->clock;
}

/* -------------------------------------------------------------- critical */
void os_critical_enter(void)
{
    fake_os_critical_depth++;
    fake_os_criticals++;
}

void os_critical_exit(void)
{
    TEST_ASSERT_TRUE_MESSAGE(fake_os_critical_depth > 0, "fake_os: critical exit without enter");
    fake_os_critical_depth--;
}

/* ------------------------------------------------------------ CPU time */
uint64_t fake_os_idle_us;

uint64_t os_task_cpu_us(void)
{
    return board_micros();
}

uint64_t os_idle_us(void)
{
    return fake_os_idle_us;
}

/* ---------------------------------------------------------------- mutexes */
/* Mutexes and queues are taken round robin and survive fake_os_reset(): App/
 * keeps their handles in static data from one test to the next. */
os_mutex_t os_mutex_create(void)
{
    struct os_mutex *m = &mutexes[mutex_count++ % FAKE_OS_MUTEXES];
    memset(m, 0, sizeof *m);
    return m;
}

/* One thread: a taken mutex would never be given while we wait. */
bool os_mutex_take(os_mutex_t m, uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (m->taken) {
        m->refused++;
        return false;
    }
    m->taken = true;
    m->takes++;
    return true;
}

void os_mutex_give(os_mutex_t m)
{
    m->taken = false;
}

static struct os_sem sems[FAKE_OS_MUTEXES];
static size_t sem_count;

os_sem_t os_sem_create_binary(void)
{
    struct os_sem *sem = &sems[sem_count++ % FAKE_OS_MUTEXES];
    sem->taken = false;
    return sem;
}

bool os_sem_take(os_sem_t s, uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (s->taken) {
        return false;
    }
    s->taken = true;
    return true;
}

void os_sem_give(os_sem_t s)
{
    s->taken = false;
}

/* ------------------------------------------------------------------- heap */
void *os_alloc(size_t size)
{
    size = (size + 7U) & ~(size_t)7U;
    if (size > sizeof heap - heap_used || size > fake_os_heap_free) {
        return NULL;
    }
    void *p = &heap[heap_used];
    heap_used += size;
    fake_os_heap_free -= size; /* os_heap_free() sees the allocation, as on the board */
    return p;
}

/* ----------------------------------------------------------------- queues */
os_queue_t os_queue_create(size_t length, size_t item_size)
{
    TEST_ASSERT_TRUE_MESSAGE(length > 0U && item_size > 0U &&
                                 length * item_size <= FAKE_OS_QUEUE_BYTES,
                             "fake_os: queue too large for the fake");
    struct os_queue *q = &queues[queue_count++ % FAKE_OS_QUEUES];
    memset(q, 0, sizeof *q);
    q->length = length;
    q->item_size = item_size;
    return q;
}

bool os_queue_send(os_queue_t q, const void *item, uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (q->count == q->length) {
        return false;
    }
    const size_t slot = (q->head + q->count) % q->length;
    memcpy(&q->buf[slot * q->item_size], item, q->item_size);
    q->count++;
    return true;
}

bool os_queue_peek(os_queue_t q, void *item, uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (q->count == 0U) {
        return false;
    }
    memcpy(item, &q->buf[q->head * q->item_size], q->item_size);
    return true;
}

bool os_queue_receive(os_queue_t q, void *item, uint32_t timeout_ms)
{
    if (!os_queue_peek(q, item, timeout_ms)) {
        return false;
    }
    q->head = (q->head + 1U) % q->length;
    q->count--;
    return true;
}

size_t os_queue_waiting(os_queue_t q)
{
    return q->count;
}

/* ---------------------------------------------------------- notifications */
void os_notify(os_task_t t)
{
    t->notified++;
    if (fake_os_on_notify != NULL) {
        fake_os_on_notify(t);
    }
}

void os_notify_from_isr(os_task_t t)
{
    t->notified++;
}

bool os_notify_wait(uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (fake_os_current == NULL || fake_os_current->notified == 0U) {
        return false;
    }
    fake_os_current->notified = 0;
    return true;
}
