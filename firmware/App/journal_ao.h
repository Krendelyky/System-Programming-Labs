/*
 * Journal (LR5): the active object that owns the W25Q32 (SPI2): the event
 * journal (FR-10), the settings (FR-11) and the flash commands of the console.
 * It replaces the logger task of LR4, the journal lock and the SPI lock.
 *
 * Input:
 *  - LOG_REQ: one record with or without a picture (LogReqEvt), from the
 *    product (journal_log, journal_store). Any task or AO may send one; none of
 *    them ever waits for the flash.
 *  - FLASH_REQ: a console command that uses the flash (journal_command):
 *    log, dump <n>, spi_id, spi_write, the settings commands (flash_cmd.h).
 *  - PRINT_NEXT: the Console took the last line of a reply, the next may go.
 *
 * States: opening (the start-up: JOURNAL_START runs the hook of the product
 * in one step, flash check, journal_init, settings; JOURNAL_READY back); idle
 * (nothing to write, the spare slot is erased); busy with erasing
 * and programming (one flash step per run-to-completion step, the chip polled
 * by a one-shot time event every millisecond; the erase and program steps are
 * the step machine of journal.c, busy only follows which one runs); retry (a
 * flash error: wait JOURNAL_RETRY_MS, then go on); answering (a console command
 * prints its reply, one line per PRINT_NEXT). A command waits (deferred) while
 * the flash works; records that come meanwhile only join the queue of journal.c.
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
#include "flash_cmd.h"
#include "journal.h"
#include "qpc.h"
#include "selftest.h"

/* Time between two polls of a running erase or program. */
#define JOURNAL_POLL_MS 1U

/* A reply line that found no event or no room in the Console queue is sent
 * again after this time. */
#define JOURNAL_RESEND_MS 10U

/* Console commands that wait while the flash works. */
#define JOURNAL_DEFER_LEN 2U

/* One record for the journal. image: NULL or the frame buffer of the camera. */
typedef struct {
    QEvt super;
    event_t event;
    const uint8_t *image;
    uint32_t len;
} LogReqEvt;

/* One console command for the flash. */
typedef struct {
    QEvt super;
    uint8_t op; /* flash_cmd_op_t */
    char arg[FLASH_CMD_ARG_MAX];
} FlashReqEvt;

/* Where the Journal reports its flash steps (the "journal" STAT row). */
typedef struct {
    void (*ran)(void *ctx, uint64_t start_us, uint32_t spent_us);
    void *ctx;
} journal_meter_t;

/* The start-up of the flash: adds its self-test checks to c, opens the
 * journal (its boot number into boot) and the settings (into cfg). */
typedef struct {
    void (*open)(void *ctx, selftest_count_t *c, uint32_t *boot, config_t *cfg);
    void *ctx;
} journal_startup_t;

extern QActive * const AO_Journal;

/** Constructor: call once before QActive_start(). startup NULL (host tests):
 *  j must be opened (journal_init) before the first record comes. The
 *  commands are bound with flash_cmd_bind(). */
void Journal_ctor(journal_t *j, const journal_meter_t *meter, const journal_startup_t *startup);

/** A record without a picture. False if no event or no queue room was left:
 *  the record is lost (counted in journal_requests_lost). */
bool journal_log(const event_t *e);

/** A record with the frame of the camera (image may be NULL: no picture). The
 *  frame stays busy until the record is written or dropped. */
bool journal_store(const event_t *e, const uint8_t *image, size_t len);

/** A console command for the flash; arg may be NULL. Its reply comes later,
 *  from the Journal. Before the Journal runs (host tests) the command runs at
 *  once in the caller. False if it could not be sent (nothing will answer). */
bool journal_command(flash_cmd_op_t op, const char *arg);

/** The frame buffer is still read by a record waiting to be written. */
bool journal_frame_busy(void);

/** Records that never reached the Journal. */
uint32_t journal_requests_lost(void);

#endif /* APP_JOURNAL_AO_H */
