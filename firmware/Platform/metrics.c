#include "metrics.h"

#include <stdio.h>

#include "board.h"
#include "os.h"

#define LINE_SIZE 128U

static os_task_info_t tasks[OS_MAX_TASKS];

#define TRACE_WINDOW_MS     1000U
#define TICK_WINDOW_MS      1000U
#define SWITCH_SAMPLES      100U
/* A priority no AO has (1..3 and 5..9 are taken, docs/qp-design.md), so the code
 * on the PB1, PB2, PB4, PB5 pins names it. The AOs of priority 5..9 (Env up to
 * I2cBus) are above it and can preempt a sample: the minimum of the samples is
 * the clean switch, the maximum includes them. */
#define PROBE_PRIORITY      4U
#define PROBE_STACK_WORDS   128U

static os_task_t probe;
static const metrics_marker_t *marker;

static void marker_drop(void)
{
    if (marker != NULL) {
        marker->drop();
    }
}

static void marker_raise(void)
{
    if (marker != NULL) {
        marker->raise();
    }
}
static volatile uint32_t probe_cycles;
static volatile bool probe_ran;

/* newlib-nano has no %llu: seconds and microseconds apart. */
static const char *us_text(char *buf, size_t size, uint64_t us)
{
    const unsigned long seconds = (unsigned long)(us / 1000000U);
    const unsigned long rest = (unsigned long)(us % 1000000U);
    if (seconds != 0UL) {
        (void)snprintf(buf, size, "%lu%06lu", seconds, rest);
    } else {
        (void)snprintf(buf, size, "%lu", rest);
    }
    return buf;
}

static void print_stack(const char *name, uint32_t size, uint32_t free_bytes,
                        metrics_print_t print, void *ctx)
{
    char line[LINE_SIZE];
    const uint32_t used = size > free_bytes ? size - free_bytes : 0U;
    (void)snprintf(line, sizeof line, "STACK name=%s size=%lu used=%lu free=%lu", name,
                   (unsigned long)size, (unsigned long)used, (unsigned long)free_bytes);
    print(ctx, line);
}

/* Bytes; "used" is the deepest the stack has ever been. */
static void print_stacks(size_t n, metrics_print_t print, void *ctx)
{
    uint32_t size = 0, free_bytes = 0;
    for (size_t i = 0; i < n; i++) {
        const uint32_t s = tasks[i].stack_words * 4U;
        const uint32_t f = tasks[i].stack_free_words * 4U;
        print_stack(tasks[i].name, s, f, print, ctx);
        size += s;
        free_bytes += f;
    }
    print_stack("total", size, free_bytes, print, ctx);
}

void metrics_tasks(metrics_print_t print, void *ctx)
{
    const size_t n = os_tasks_info(tasks, OS_MAX_TASKS);
    const uint64_t now = board_micros();
    char line[LINE_SIZE], t[24];
    (void)snprintf(line, sizeof line, "TASKS n=%u t_us=%s", (unsigned)n,
                   us_text(t, sizeof t, now));
    print(ctx, line);
    for (size_t i = 0; i < n; i++) {
        const os_task_info_t *k = &tasks[i];
        const uint32_t permille = now != 0U ? (uint32_t)(k->cpu_us * 1000U / now) : 0U;
        (void)snprintf(line, sizeof line,
                       "TASK name=%s num=%lu prio=%u state=%c cpu_us=%s cpu_pct=%lu.%lu",
                       k->name, (unsigned long)k->number, k->priority, k->state,
                       us_text(t, sizeof t, k->cpu_us), (unsigned long)(permille / 10U),
                       (unsigned long)(permille % 10U));
        print(ctx, line);
    }
    print_stacks(n, print, ctx);
}

void metrics_heap(metrics_print_t print, void *ctx)
{
    char line[LINE_SIZE];
    (void)snprintf(line, sizeof line, "HEAP total=%lu free=%lu min_ever_free=%lu",
                   (unsigned long)os_heap_total(), (unsigned long)os_heap_free(),
                   (unsigned long)os_heap_min_free());
    print(ctx, line);
}

static const char *task_name(size_t n, uint32_t number)
{
    for (size_t i = 0; i < n; i++) {
        if (tasks[i].number == number) {
            return tasks[i].name;
        }
    }
    return "gone"; /* a task that has been deleted since, such as app */
}

void metrics_trace(metrics_print_t print, void *ctx)
{
    os_trace_start();
    /* One sleep: polling would put the console's own switches into the record,
     * which stops by itself when it is full. */
    os_delay_ms(TRACE_WINDOW_MS);
    os_trace_stop(); /* the printing below is not in the record */
    const size_t count = os_trace_count();
    const size_t n = os_tasks_info(tasks, OS_MAX_TASKS);
    const uint32_t first = count != 0U ? os_trace_get(0).t_us : 0U;
    const uint32_t span = count != 0U ? os_trace_get(count - 1U).t_us - first : 0U;
    char line[LINE_SIZE];
    (void)snprintf(line, sizeof line, "TRACE n=%u span_us=%lu switches=%lu", (unsigned)count,
                   (unsigned long)span, (unsigned long)os_switch_count());
    print(ctx, line);
    for (size_t i = 0; i < count; i++) {
        const os_switch_t sw = os_trace_get(i);
        (void)snprintf(line, sizeof line, "TRACE t_us=%lu task=%s",
                       (unsigned long)(sw.t_us - first), task_name(n, sw.number));
        print(ctx, line);
    }
}

void metrics_probe_woken(void)
{
    probe_cycles = board_cycles();
    marker_drop();
    probe_ran = true;
}

/* The task body never returns, so the host tests cannot call it. */
/* LCOV_EXCL_START */
static void probe_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (os_notify_wait(OS_WAIT_FOREVER)) {
            metrics_probe_woken();
        }
    }
}
/* LCOV_EXCL_STOP */

void metrics_start(const metrics_marker_t *m)
{
    marker = m;
    probe = os_task_create(probe_task, "swprobe", PROBE_STACK_WORDS, PROBE_PRIORITY, NULL);
}

void metrics_switch_cost(metrics_print_t print, void *ctx)
{
    uint32_t n = 0, min = 0, max = 0;
    uint64_t sum = 0;
    marker_drop(); /* the probe drops it after every sample */
    for (unsigned i = 0; i < SWITCH_SAMPLES && probe != NULL; i++) {
        os_delay_ms(1U); /* separate pulses; the others get the CPU */
        probe_ran = false;
        marker_raise();
        const uint32_t before = board_cycles();
        os_notify(probe); /* the probe preempts here */
        if (!probe_ran) {
            continue;
        }
        const uint32_t cycles = probe_cycles - before;
        min = n == 0U || cycles < min ? cycles : min;
        max = cycles > max ? cycles : max;
        sum += cycles;
        n++;
    }
    marker_raise(); /* held by the console while the command runs */
    const uint32_t avg = n != 0U ? (uint32_t)(sum / n) : 0U;
    const uint32_t per_us = board_cycles_per_us();
    char line[160];
    (void)snprintf(line, sizeof line,
                   "SWITCH n=%lu min_cycles=%lu avg_cycles=%lu max_cycles=%lu "
                   "min_ns=%lu avg_ns=%lu max_ns=%lu",
                   (unsigned long)n, (unsigned long)min, (unsigned long)avg, (unsigned long)max,
                   (unsigned long)(min * 1000ULL / per_us), (unsigned long)(avg * 1000ULL / per_us),
                   (unsigned long)(max * 1000ULL / per_us));
    print(ctx, line);
}

void metrics_tick_cost(metrics_print_t print, void *ctx)
{
    os_tick_cost_start();
    os_delay_ms(TICK_WINDOW_MS);
    os_tick_cost_stop();
    const os_tick_cost_t t = os_tick_cost();
    const uint32_t per_us = board_cycles_per_us();
    const uint32_t avg = t.count != 0U ? (uint32_t)(t.sum_cycles / t.count) : 0U;
    char line[LINE_SIZE];
    (void)snprintf(line, sizeof line,
                   "TICK n=%lu min_cycles=%lu avg_cycles=%lu max_cycles=%lu avg_ns=%lu "
                   "max_ns=%lu cpu_ppm=%lu",
                   (unsigned long)t.count, (unsigned long)t.min_cycles, (unsigned long)avg,
                   (unsigned long)t.max_cycles, (unsigned long)(avg * 1000ULL / per_us),
                   (unsigned long)(t.max_cycles * 1000ULL / per_us),
                   (unsigned long)(t.sum_cycles * 1000U / ((uint64_t)per_us * TICK_WINDOW_MS)));
    print(ctx, line);
}
