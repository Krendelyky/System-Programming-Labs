/*
 * Journal (LR5): the active object that writes the event journal into the
 * W25Q32 (FR-10). It replaces the logger task of LR4.
 *
 * Input: LOG_REQ, one record with or without a picture (LogReqEvt), from the
 * product (journal_log, journal_store). Any task or AO may send one; none of
 * them ever waits for the flash.
 *
 * States: idle (nothing to write, the spare slot is erased), busy with erasing
 * and programming (one flash step per run-to-completion step, the chip is
 * polled by a one-shot time event every millisecond) and retry (a flash error:
 * wait JOURNAL_RETRY_MS, then go on). The erase and program steps themselves
 * are the step machine of journal.c; busy only follows which one runs.
 *
 * The picture: the camera has one frame buffer. journal_store() marks it busy,
 * and the Journal frees it once the record that reads it is written or
 * dropped; until then the camera takes no new frame (journal_frame_busy).
 */
#ifndef APP_JOURNAL_AO_H
#define APP_JOURNAL_AO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "events.h"
#include "journal.h"
#include "qpc.h"

/* Time between two polls of a running erase or program. */
#define JOURNAL_POLL_MS 1U

/* One record for the journal. image: NULL or the frame buffer of the camera. */
typedef struct {
    QEvt super;
    event_t event;
    const uint8_t *image;
    uint32_t len;
} LogReqEvt;

/* Where the Journal reports its steps (the "journal" STAT row). LR5 step 6,
 * until the console reaches the flash through the Journal: lock and unlock
 * keep a console command and a flash step apart. */
typedef struct {
    void (*ran)(void *ctx, uint64_t start_us, uint32_t spent_us);
    void (*lock)(void *ctx);
    void (*unlock)(void *ctx);
    void *ctx;
} journal_meter_t;

extern QActive * const AO_Journal;

/** Constructor: call once before QActive_start(). j must be opened
 *  (journal_init) before the first record is sent. */
void Journal_ctor(journal_t *j, const journal_meter_t *meter);

/** A record without a picture. False if no event or no queue room was left:
 *  the record is lost (counted in journal_requests_lost). */
bool journal_log(const event_t *e);

/** A record with the frame of the camera (image may be NULL: no picture). The
 *  frame stays busy until the record is written or dropped. */
bool journal_store(const event_t *e, const uint8_t *image, size_t len);

/** The frame buffer is still read by a record waiting to be written. */
bool journal_frame_busy(void);

/** Records that never reached the Journal. */
uint32_t journal_requests_lost(void);

#endif /* APP_JOURNAL_AO_H */
