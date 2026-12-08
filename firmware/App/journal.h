/*
 * Event journal in the W25Q32 (FR-10) and the boot counter (FR-13).
 *
 * A ring of JOURNAL_SLOTS slots. A slot is one header sector and five sectors
 * for the snapshot. The header is programmed last and protected by a CRC, so a
 * record interrupted by a power loss is simply not there. The slot after the
 * newest record is kept erased, which leaves JOURNAL_SLOTS - 1 records.
 *
 * Writing never waits for the flash: journal_task() starts one operation or
 * polls the running one. Reading blocks until the chip is ready.
 */
#ifndef APP_JOURNAL_H
#define APP_JOURNAL_H

#include <stdbool.h>

#include "events.h"
#include "w25q.h"

#define JOURNAL_SLOTS        24U
#define JOURNAL_SLOT_SECTORS 6U
#define JOURNAL_SLOT_SIZE    (JOURNAL_SLOT_SECTORS * W25Q_SECTOR_SIZE)
#define JOURNAL_IMAGE_MAX    ((JOURNAL_SLOT_SECTORS - 1U) * W25Q_SECTOR_SIZE)
#define JOURNAL_PENDING      4U

/* Flash map above the ring; 0x3FF000 stays the console test sector. */
#define JOURNAL_BOOT_SECTOR_A 0x3FD000UL
#define JOURNAL_BOOT_SECTOR_B 0x3FE000UL

/* After a flash error the journal tries again, but not on every pass. */
#define JOURNAL_RETRY_MS 1000U

typedef struct {
    uint32_t magic, seq, type, boot;
    uint32_t t_us_low, t_us_high;
    int32_t value;
    uint32_t image_len, image_crc;
    uint32_t crc; /* of all fields above */
} journal_header_t;

typedef struct {
    uint32_t slot, seq;
    event_t event;
    uint32_t image_len, image_crc;
} journal_record_t;

typedef struct {
    event_t event;
    const uint8_t *image; /* owned by the caller until the record is written */
    size_t len;
} journal_entry_t;

typedef enum { JOURNAL_ERASE = 0, JOURNAL_READY, JOURNAL_IMAGE, JOURNAL_HEADER } journal_state_t;

typedef struct {
    w25q_t flash;
    bool ok;           /* flash identified and scanned */
    uint32_t boot;     /* number of this boot */
    uint32_t valid;    /* bit i: slot i holds a record */
    uint32_t next_slot, next_seq;
    journal_state_t state;
    uint32_t step;     /* sector being erased or image bytes written */
    bool in_flight;    /* an erase or program was started and not yet confirmed */
    uint32_t retry_at_ms;
    bool backing_off;
    journal_entry_t pending[JOURNAL_PENDING];
    size_t head, count;
    journal_header_t header; /* of the record being written */
    uint32_t written, dropped, errors;
} journal_t;

/* Identifies the flash, finds the newest record and counts this boot. Blocks. */
bus_status_t journal_init(journal_t *j, const spi_dev_t *spi, const sys_clock_t *clk);

/* Queues a record; image may be NULL. False (counted in dropped) if the queue
 * is full, the image is too large or there is no flash. */
bool journal_add(journal_t *j, const event_t *e, const uint8_t *image, size_t len);

/* One step of the writer. True if it started a flash operation or polled one. */
bool journal_task(journal_t *j);

/* Blocks until an erase or program that the writer started has finished: a busy
 * chip ignores everything but status reads, the JEDEC ID included. */
bus_status_t journal_wait(journal_t *j);

/* Nothing queued and the spare slot is erased. */
bool journal_idle(const journal_t *j);

/* A queued record still reads from this buffer. */
bool journal_uses(const journal_t *j, const uint8_t *image);

uint32_t journal_count(const journal_t *j);

/* Record n counted from the newest (0). BUS_ERR_PARAM past the end,
 * BUS_ERR_DATA if its header does not pass the CRC. */
bus_status_t journal_get(journal_t *j, uint32_t n, journal_record_t *out);

bus_status_t journal_read_image(journal_t *j, const journal_record_t *r, uint32_t offset,
                                uint8_t *buf, size_t len);

#endif /* APP_JOURNAL_H */
