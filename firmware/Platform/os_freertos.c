/*
 * os.h on FreeRTOS (LR4). Every call maps to one kernel call; the only logic
 * here is the conversion of milliseconds to ticks and what to do before the
 * scheduler runs (main() and board_init() use the buses before it starts).
 */
#include "os.h"

#include "FreeRTOS.h"
#include "queue.h"
#include "semphr.h"
#include "task.h"

#include "board.h"

/* Rounds up, so a short positive wait is never a zero (a mere yield). */
static TickType_t ticks(uint32_t ms)
{
    if (ms == OS_WAIT_FOREVER) {
        return portMAX_DELAY;
    }
    const uint64_t t = ((uint64_t)ms * configTICK_RATE_HZ + 999U) / 1000U;
    return t >= portMAX_DELAY ? portMAX_DELAY - 1U : (TickType_t)t;
}

static bool running(void)
{
    return xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED;
}

/* ------------------------------------------------------------------ tasks */
os_task_t os_task_create(void (*fn)(void *arg), const char *name, uint32_t stack_words,
                         unsigned priority, void *arg)
{
    TaskHandle_t t = NULL;
    const BaseType_t created = xTaskCreate(fn, name, (configSTACK_DEPTH_TYPE)stack_words, arg,
                                           (UBaseType_t)priority, &t);
    configASSERT(created == pdPASS);
    return (os_task_t)t;
}

void os_delay_ms(uint32_t ms)
{
    vTaskDelay(ticks(ms));
}

void os_period_start(os_period_t *p)
{
    p->last_tick = (uint32_t)xTaskGetTickCount();
}

void os_period_wait(os_period_t *p, uint32_t period_ms)
{
    TickType_t last = (TickType_t)p->last_tick;
    (void)xTaskDelayUntil(&last, ticks(period_ms));
    p->last_tick = (uint32_t)last;
}

uint32_t os_now_ms(void)
{
    return (uint32_t)((uint64_t)xTaskGetTickCount() * 1000U / configTICK_RATE_HZ);
}

/* Before the scheduler starts there is no task to block: spin on the HAL tick. */
static void clock_delay_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    if (running()) {
        os_delay_ms(ms);
    } else {
        board_clock()->delay_ms(board_clock()->ctx, ms);
    }
}

static uint32_t clock_now_ms(void *ctx)
{
    (void)ctx;
    return os_now_ms();
}

static const sys_clock_t kernel_clock = {
    .delay_ms = clock_delay_ms,
    .now_ms = clock_now_ms,
    .ctx = NULL,
};

const sys_clock_t *os_clock(void)
{
    return &kernel_clock;
}

/* -------------------------------------------------------------- critical */
void os_critical_enter(void)
{
    taskENTER_CRITICAL();
}

void os_critical_exit(void)
{
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ CPU time */
/* For the running task the V11 kernel already adds the time since it was last
 * switched in (tasks.c, ulTaskGetRunTimeCounter): adding it here as well counted
 * that part twice, and every STAT duration came out doubled on the board. */
uint64_t os_task_cpu_us(void)
{
    if (!running()) {
        return board_micros();
    }
    return ulTaskGetRunTimeCounter(NULL);
}

uint64_t os_idle_us(void)
{
    /* Up to date: the caller is a task, so the idle task is not running now. */
    return running() ? ulTaskGetIdleRunTimeCounter() : 0U;
}

/* ------------------------------------------------------------ diagnostics */
static char state_letter(eTaskState state)
{
    switch (state) {
    case eRunning:   return 'R';
    case eReady:     return 'Y';
    case eBlocked:   return 'B';
    case eSuspended: return 'S';
    default:         return 'D';
    }
}

size_t os_tasks_info(os_task_info_t *out, size_t max)
{
    /* Static: 600 bytes would be a lot for the stack of the caller. */
    static TaskStatus_t status[OS_MAX_TASKS];
    if (!running()) {
        return 0;
    }
    const size_t n = uxTaskGetSystemState(status, OS_MAX_TASKS, NULL);
    if (n > max) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        const TaskStatus_t *s = &status[i];
        const os_task_info_t info = {
            .name = s->pcTaskName,
            .number = (uint32_t)s->xTaskNumber,
            .priority = (unsigned)s->uxCurrentPriority,
            .state = state_letter(s->eCurrentState),
            .cpu_us = s->ulRunTimeCounter,
            /* The kernel aligns the top of the stack down to 8 bytes, so the
             * recorded end is the last but one word of an even sized stack. */
            .stack_words = (uint32_t)(s->pxEndOfStack - s->pxStackBase) + 2U,
            .stack_free_words = (uint32_t)s->usStackHighWaterMark,
        };
        size_t at = i; /* insertion sort by number */
        while (at > 0U && out[at - 1U].number > info.number) {
            out[at] = out[at - 1U];
            at--;
        }
        out[at] = info;
    }
    return n;
}

/* ------------------------------------------------------------------- heap */
size_t os_heap_total(void)
{
    return configTOTAL_HEAP_SIZE;
}

size_t os_heap_free(void)
{
    return xPortGetFreeHeapSize();
}

size_t os_heap_min_free(void)
{
    return xPortGetMinimumEverFreeHeapSize();
}

/* ------------------------------------------------------------------ trace */
/* Two arrays: 1.3 KB, where an array of structures would take 2 KB. */
static uint32_t trace_t_us[OS_TRACE_LENGTH];
static uint8_t trace_task[OS_TRACE_LENGTH];
static volatile size_t trace_len;
static volatile bool tracing;
static volatile uint32_t switches;
static uint32_t current_number;

/* From the kernel, inside the context switch: short, no calls into the kernel.
 * It also runs when the same task is chosen again; that is not a switch. */
void os_trace_switched_in(uint32_t task_number, uint32_t priority)
{
    if (task_number == current_number) {
        return;
    }
    current_number = task_number;
    board_prio_pins(priority);
    switches++;
    if (tracing && trace_len < OS_TRACE_LENGTH) {
        trace_t_us[trace_len] = (uint32_t)board_micros();
        trace_task[trace_len] = (uint8_t)task_number;
        trace_len++;
    }
}

/* LR5: the deepest fill of the AO queues (QSTAT). The QP port for
 * FreeRTOS keeps no minimum of free entries (QActive_getQueueMin() is 0), so
 * the kernel's receive trace does it: a short look-up inside the receive. */
static void *watched[OS_QUEUE_WATCH];
static uint16_t watched_max[OS_QUEUE_WATCH];
static volatile uint32_t watched_count;

bool os_queue_watch(void *queue)
{
    bool ok = false;
    taskENTER_CRITICAL();
    if (watched_count < OS_QUEUE_WATCH) {
        watched[watched_count] = queue;
        watched_max[watched_count] = (uint16_t)uxQueueMessagesWaiting((QueueHandle_t)queue);
        watched_count++;
        ok = true;
    }
    taskEXIT_CRITICAL();
    return ok;
}

uint16_t os_queue_max_used(const void *queue)
{
    uint16_t max = 0U;
    taskENTER_CRITICAL();
    for (uint32_t i = 0; i < watched_count; i++) {
        if (watched[i] == queue) {
            max = watched_max[i];
            break;
        }
    }
    taskEXIT_CRITICAL();
    return max;
}

/* From the kernel, inside the receive's critical section: short, no kernel calls. */
void os_trace_queue_rx(void *queue, uint32_t waiting)
{
    for (uint32_t i = 0; i < watched_count; i++) {
        if (watched[i] == queue) {
            if (waiting > watched_max[i]) {
                watched_max[i] = (uint16_t)waiting;
            }
            return;
        }
    }
}

void os_trace_start(void)
{
    taskENTER_CRITICAL();
    trace_len = 0;
    tracing = true;
    taskEXIT_CRITICAL();
}

void os_trace_stop(void)
{
    tracing = false;
}

size_t os_trace_count(void)
{
    return trace_len;
}

os_switch_t os_trace_get(size_t index)
{
    return (os_switch_t){ .t_us = trace_t_us[index], .number = trace_task[index] };
}

uint32_t os_switch_count(void)
{
    return switches;
}

/* ------------------------------------------------------------------- tick */
static os_tick_cost_t tick_cost;
static volatile bool tick_measured;

void xPortSysTickHandler(void); /* port.c */

/* The vector, around the handler of the port (so FreeRTOSConfig.h does not give
 * that one the CMSIS name). Lowest priority: a longer max is another interrupt. */
void SysTick_Handler(void)
{
    const uint32_t before = board_cycles();
    xPortSysTickHandler();
    const uint32_t cycles = board_cycles() - before;
    if (tick_measured) {
        if (tick_cost.count == 0U || cycles < tick_cost.min_cycles) {
            tick_cost.min_cycles = cycles;
        }
        if (cycles > tick_cost.max_cycles) {
            tick_cost.max_cycles = cycles;
        }
        tick_cost.sum_cycles += cycles;
        tick_cost.count++;
    }
}

void os_tick_cost_start(void)
{
    taskENTER_CRITICAL();
    tick_cost = (os_tick_cost_t){ 0 };
    tick_measured = true;
    taskEXIT_CRITICAL();
}

void os_tick_cost_stop(void)
{
    tick_measured = false;
}

os_tick_cost_t os_tick_cost(void)
{
    return tick_cost;
}

/* ---------------------------------------------------------------- mutexes */
os_mutex_t os_mutex_create(void)
{
    SemaphoreHandle_t m = xSemaphoreCreateMutex();
    configASSERT(m != NULL);
    return (os_mutex_t)m;
}

/* Before the scheduler there is one thread of control: nothing to exclude. */
bool os_mutex_take(os_mutex_t m, uint32_t timeout_ms)
{
    if (!running()) {
        return true;
    }
    return xSemaphoreTake((SemaphoreHandle_t)m, ticks(timeout_ms)) == pdTRUE;
}

void os_mutex_give(os_mutex_t m)
{
    if (running()) {
        (void)xSemaphoreGive((SemaphoreHandle_t)m);
    }
}

os_sem_t os_sem_create_binary(void)
{
    SemaphoreHandle_t s = xSemaphoreCreateBinary(); /* created taken */
    configASSERT(s != NULL);
    (void)xSemaphoreGive(s);
    return (os_sem_t)s;
}

bool os_sem_take(os_sem_t s, uint32_t timeout_ms)
{
    if (!running()) {
        return true;
    }
    return xSemaphoreTake((SemaphoreHandle_t)s, ticks(timeout_ms)) == pdTRUE;
}

void os_sem_give(os_sem_t s)
{
    if (running()) {
        (void)xSemaphoreGive((SemaphoreHandle_t)s);
    }
}

/* ------------------------------------------------------------------- heap */
void *os_alloc(size_t size)
{
    return pvPortMalloc(size); /* NULL: vApplicationMallocFailedHook stops first */
}

/* ----------------------------------------------------------------- queues */
os_queue_t os_queue_create(size_t length, size_t item_size)
{
    QueueHandle_t q = xQueueCreate((UBaseType_t)length, (UBaseType_t)item_size);
    configASSERT(q != NULL);
    return (os_queue_t)q;
}

bool os_queue_send(os_queue_t q, const void *item, uint32_t timeout_ms)
{
    /* Before the scheduler a full queue cannot drain: never block there. */
    const TickType_t wait = running() ? ticks(timeout_ms) : 0U;
    return xQueueSend((QueueHandle_t)q, item, wait) == pdTRUE;
}

bool os_queue_receive(os_queue_t q, void *item, uint32_t timeout_ms)
{
    const TickType_t wait = running() ? ticks(timeout_ms) : 0U;
    return xQueueReceive((QueueHandle_t)q, item, wait) == pdTRUE;
}

bool os_queue_peek(os_queue_t q, void *item, uint32_t timeout_ms)
{
    const TickType_t wait = running() ? ticks(timeout_ms) : 0U;
    return xQueuePeek((QueueHandle_t)q, item, wait) == pdTRUE;
}

size_t os_queue_waiting(os_queue_t q)
{
    return (size_t)uxQueueMessagesWaiting((QueueHandle_t)q);
}

/* ---------------------------------------------------------- notifications */
void os_notify(os_task_t t)
{
    (void)xTaskNotifyGive((TaskHandle_t)t);
}

void os_notify_from_isr(os_task_t t)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR((TaskHandle_t)t, &woken);
    portYIELD_FROM_ISR(woken);
}

bool os_notify_wait(uint32_t timeout_ms)
{
    return ulTaskNotifyTake(pdTRUE, ticks(timeout_ms)) != 0U;
}
