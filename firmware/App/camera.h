/*
 * Camera (LR5): the active object that owns the OV7670 frame pins and the
 * frame buffer (19.2 KB). It replaces the camera task of LR4 and its queue of
 * incidents.
 *
 * Input: INCIDENT (published by the Controller): an incident gets a picture
 * (FR-09, at most one every 3 s); CAMERA_FRAME from the VSYNC interrupt (a
 * frame starts); STORE_DONE from the Journal (the frame is written, the buffer
 * is free again); I2C_DONE with the exposure of the camera (FR-08).
 *
 * Output: the record of every incident to the Journal (journal_store, with the
 * frame or without it: rate limit, busy buffer, failed frame) and a
 * LIGHT_SAMPLE once a second for the light detector.
 *
 * States: starting (until the start-up of the product is over: the bus is the
 * self-test's) and active with idle (no picture under way), waiting (for the
 * frame start, at most CAMERA_FRAME_WAIT_MS) and storing (the Journal still
 * writes the frame). active owns the light period, so the light goes on in
 * every substate. The frame itself is read in one step with the scheduler
 * suspended for 0.39 s, the documented exception of docs/qp-design.md.
 *
 * LR5 step 8: the console command snap comes as CAMERA_SNAP. In idle the next
 * frame goes into the frame buffer without a record; the buffer is lent to the
 * Console with SNAP_DONE and comes back with camera_snap_done() (STORE_DONE),
 * so the Camera waits in storing meanwhile. Outside idle snap is answered at
 * once with BUS_ERR_BUSY and no frame.
 *
 * DBG_MARKER (FR-09 on the analyzer): the Controller holds it when it raises
 * an incident; the Camera releases it once that incident has its picture or is
 * refused.
 */
#ifndef APP_CAMERA_H
#define APP_CAMERA_H

#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "qpc.h"
#include "snapshot.h"

/* FR-08: the exposure once a second; the automatic exposure follows a change
 * within a few frames (0.4 s each). */
#define LIGHT_PERIOD_MS 1000U

/* No frame start within this time: the picture failed. */
#if defined(EXP_SHORT_TIMEOUT)
#define CAMERA_FRAME_WAIT_MS 60U /* 9.3.6: shorter than the wait for a frame */
#else
#define CAMERA_FRAME_WAIT_MS 1000U
#endif

/* What the Camera counts in the rows of the task table. */
typedef enum { CAMERA_SNAPSHOT = 0, CAMERA_LIGHT, CAMERA_KIND_COUNT } camera_kind_t;

typedef struct {
    void (*ran)(void *ctx, camera_kind_t kind, uint64_t start_us, uint32_t spent_us);
    void *ctx;
} camera_meter_t;

/* The frame of snap for the Console (SNAP_DONE). */
typedef struct {
    QEvt super;
    uint8_t status;             /* bus_status_t of the frame */
    board_cam_frame_info_t info; /* timing of the frame */
    const uint8_t *frame;       /* SNAPSHOT_SIZE bytes, lent; NULL: no frame */
} SnapDoneEvt;

extern QActive * const AO_Camera;

/** Constructor: call once before QActive_start(). bus: the I2cBus AO (the
 *  exposure goes through it); snap: the frame buffer and its counters. */
void Camera_ctor(QActive *bus, snapshot_t *snap, const camera_meter_t *meter);

/** The snap command (from the Console): SNAP_DONE follows. False if the
 *  Camera does not run (host tests) or it could not be posted. */
bool camera_snap(void);

/** The Console has printed the frame of a SNAP_DONE with a frame: the buffer
 *  is the Camera's again. */
void camera_snap_done(void);

#endif /* APP_CAMERA_H */
