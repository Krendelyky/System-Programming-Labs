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

size_t os_heap_free(void)
{
    return xPortGetFreeHeapSize();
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
