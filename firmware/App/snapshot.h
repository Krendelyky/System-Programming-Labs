/*
 * Snapshot of an incident (FR-09): 160x120 grayscale, at most one every 3 s.
 * The pixels come from board_camera_capture(); the buffer stays untouched while
 * the journal still writes it (buffer_busy). DBG_MARKER is high during the
 * capture, so the analyzer can measure the capture time; it rises after
 * detection, not at the incident itself.
 */
#ifndef APP_SNAPSHOT_H
#define APP_SNAPSHOT_H

#include <stdbool.h>

#include "journal.h"

#define SNAPSHOT_WIDTH       160U
#define SNAPSHOT_HEIGHT      120U
#define SNAPSHOT_SIZE        (SNAPSHOT_WIDTH * SNAPSHOT_HEIGHT)
#define SNAPSHOT_INTERVAL_MS 3000U

typedef struct {
    uint8_t frame[SNAPSHOT_SIZE];
    bool taken_once;
    uint32_t last_ms; /* start of the last capture that was attempted */
    uint32_t taken, limited, busy, failed;
} snapshot_t;

void snapshot_init(snapshot_t *s);

/*
 * Captures a frame if the rate limit and the buffer allow it (buffer_busy: a
 * record of the journal still reads it). Blocks for the whole frame. Returns
 * the frame, or NULL (the counters say why).
 */
const uint8_t *snapshot_take(snapshot_t *s, bool buffer_busy, uint32_t now_ms);

#endif /* APP_SNAPSHOT_H */
