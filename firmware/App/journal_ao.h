/*
 * Journal (LR5): the active object that owns the W25Q32 (SPI2): the event
 * journal (FR-10), the settings (FR-11) and the flash commands of the console.
 * It replaces the logger task of LR4, the journal lock and the SPI lock.
 *
 * Input:
 *  - INCIDENT (published by the Controller): a sensor lost or back is
 *    recorded at once; an incident is the Camera's, which records it with its
 *    picture.
 *  - LOG_REQ: one record with or without a picture (LogReqEvt, journal_log,
 *    journal_store). Nobody ever waits for the flash. A record with the frame
 *    of the Camera is answered with STORE_DONE once it is written (or dropped):
 *    the frame buffer is the Camera's again.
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
    QActive *reply_to; /* with an image: gets STORE_DONE */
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

/** A record with the frame of the Camera (image may be NULL: no picture). With
 *  a frame, owner gets STORE_DONE (static) once the record no longer reads it;
 *  until then the frame must stay untouched. False: not sent, no STORE_DONE. */
bool journal_store(const event_t *e, const uint8_t *image, size_t len, QActive *owner);

/** A console command for the flash; arg may be NULL. Its reply comes later,
 *  from the Journal. Before the Journal runs (host tests) the command runs at
 *  once in the caller. False if it could not be sent (nothing will answer). */
bool journal_command(flash_cmd_op_t op, const char *arg);

/* LR5: the queue of deferred commands, for QSTAT. */
QEQueue const *journal_deferred(void);

/** Records that never reached the Journal. */
uint32_t journal_requests_lost(void);

/** Console commands for the flash that were dropped: none was free in the
 *  defer queue while the flash worked or a reply went out, or the command
 *  never reached the Journal. */
uint32_t journal_commands_dropped(void);

#endif /* APP_JOURNAL_AO_H */
