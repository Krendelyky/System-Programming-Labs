#include "snapshot.h"

#include <string.h>

void snapshot_init(snapshot_t *s)
{
    memset(s, 0, sizeof *s);
}

bool snapshot_allowed(snapshot_t *s, uint32_t now_ms)
{
    if (s->taken_once && now_ms - s->last_ms < SNAPSHOT_INTERVAL_MS) {
        s->limited++;
        return false;
    }
    s->taken_once = true;
    s->last_ms = now_ms;
    return true;
}
