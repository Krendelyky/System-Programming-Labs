#include "metrics.h"

#include <stdio.h>

#include "board.h"
#include "os.h"

#define LINE_SIZE 128U

static os_task_info_t tasks[OS_MAX_TASKS];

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
