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
 * DBG_MARKER (FR-09 on the analyzer): the Controller holds it when it raises
 * an incident; the Camera releases it once that incident has its picture or is
 * refused.
 */
#ifndef APP_CAMERA_H
#define APP_CAMERA_H

#include <stdint.h>

#include "qpc.h"
#include "snapshot.h"

/* No frame start within this time: the picture failed. */
#define CAMERA_FRAME_WAIT_MS 1000U

/* What the Camera counts in the rows of the task table. */
typedef enum { CAMERA_SNAPSHOT = 0, CAMERA_LIGHT, CAMERA_KIND_COUNT } camera_kind_t;

typedef struct {
    void (*ran)(void *ctx, camera_kind_t kind, uint64_t start_us, uint32_t spent_us);
    void *ctx;
} camera_meter_t;

extern QActive * const AO_Camera;

/** Constructor: call once before QActive_start(). bus: the I2cBus AO (the
 *  exposure goes through it); snap: the frame buffer and its counters. */
void Camera_ctor(QActive *bus, snapshot_t *snap, const camera_meter_t *meter);

#endif /* APP_CAMERA_H */
