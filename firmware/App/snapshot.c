#include "snapshot.h"

#include <string.h>

#include "board.h"

void snapshot_init(snapshot_t *s)
{
    memset(s, 0, sizeof *s);
}

const uint8_t *snapshot_take(snapshot_t *s, const journal_t *journal, uint32_t now_ms)
{
    if (s->taken_once && now_ms - s->last_ms < SNAPSHOT_INTERVAL_MS) {
        s->limited++;
        return NULL;
    }
    if (journal_uses(journal, s->frame)) {
        s->busy++;
        return NULL;
    }
    s->taken_once = true;
    s->last_ms = now_ms;

    const gpio_line_t *marker = board_debug_marker();
    marker->write(marker->ctx, 1);
    const bus_status_t st = board_camera_capture(s->frame, sizeof s->frame);
    marker->write(marker->ctx, 0);

    if (st != BUS_OK) {
        s->failed++;
        return NULL;
    }
    s->taken++;
    return s->frame;
}
