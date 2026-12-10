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
}
