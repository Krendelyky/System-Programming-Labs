#include "qstat.h"

#include <stdio.h>

#include "board.h"

typedef enum { ROW_QUEUE, ROW_POOL, ROW_DEFER } row_kind_t;

typedef struct {
    row_kind_t kind;
    const char *name;
    QActive const *ao;
    QEQueue const *defer;
    uint8_t pool;
    uint16_t len;
} row_t;

static row_t rows[QSTAT_MAX_ROWS];
static uint32_t row_count;

static row_t *add(row_kind_t kind, const char *name)
{
    if (row_count >= QSTAT_MAX_ROWS) {
        return NULL;
    }
    row_t *r = &rows[row_count++];
    *r = (row_t){ .kind = kind, .name = name };
    return r;
}

void qstat_reset(void)
{
    row_count = 0;
}

void qstat_add_queue(const char *name, QActive const *ao, uint16_t len)
{
    row_t *r = add(ROW_QUEUE, name);
    if (r != NULL) {
        r->ao = ao;
        r->len = len;
        (void)board_ao_queue_watch(ao);
    }
}

void qstat_add_pool(const char *name, uint8_t num, uint16_t blocks)
{
    row_t *r = add(ROW_POOL, name);
    if (r != NULL) {
        r->pool = num;
        r->len = blocks;
    }
}

void qstat_add_defer(const char *name, QEQueue const *q)
{
    row_t *r = add(ROW_DEFER, name);
    if (r != NULL) {
        r->defer = q;
        r->len = (uint16_t)(q->end + 1U); /* the ring and the front entry */
    }
}

static uint16_t max_used(const row_t *r)
{
    uint16_t min_free = 0U;
    switch (r->kind) {
    case ROW_QUEUE:
        return board_ao_queue_max_used(r->ao);
    case ROW_POOL:
        min_free = QF_getPoolMin(r->pool);
        break;
    default: {
        QF_CRIT_STAT
        QF_CRIT_ENTRY();
        min_free = (uint16_t)r->defer->nMin;
        QF_CRIT_EXIT();
        break;
    }
    }
    return min_free < r->len ? (uint16_t)(r->len - min_free) : 0U;
}

static const char *kind_name(row_kind_t kind)
{
    return kind == ROW_QUEUE ? "queue" : kind == ROW_POOL ? "pool" : "defer";
}

void qstat_print(qstat_print_t print, void *ctx)
{
    char line[96];
    for (uint32_t i = 0; i < row_count; i++) {
        const row_t *r = &rows[i];
        uint16_t used = max_used(r);
        used = used < r->len ? used : r->len;
        (void)snprintf(line, sizeof line, "QSTAT kind=%s name=%s len=%u max_used=%u min_free=%u",
                       kind_name(r->kind), r->name, (unsigned)r->len, (unsigned)used,
                       (unsigned)(r->len - used));
        print(ctx, line);
    }
}
