#include "journal.h"

#include <stddef.h>
#include <string.h>

#include "crc32.h"

#define MAGIC 0x4C4E524AUL /* "JRNL" */

/* Longest wait before a blocking read: one sector erase with a margin. */
#define READY_TIMEOUT_MS 500U

#define BOOT_ENTRY_SIZE 8U
#define BOOT_ENTRIES    (W25Q_SECTOR_SIZE / BOOT_ENTRY_SIZE)

static uint32_t slot_address(uint32_t slot)
{
    return slot * JOURNAL_SLOT_SIZE;
}

static uint32_t header_crc(const journal_header_t *h)
{
    return crc32_update(0, h, offsetof(journal_header_t, crc));
}

static bool header_valid(const journal_header_t *h)
{
    return h->magic == MAGIC && h->crc == header_crc(h) && h->type < EVENT_TYPE_COUNT &&
           h->image_len <= JOURNAL_IMAGE_MAX;
}

static bus_status_t wait_ready(journal_t *j)
{
    const sys_clock_t *clk = j->flash.clk;
    for (uint32_t waited = 0;; waited++) {
        bool busy = false;
        bus_status_t st = w25q_busy(&j->flash, &busy);
        if (st != BUS_OK || !busy) {
            return st;
        }
        if (waited >= READY_TIMEOUT_MS) {
            return BUS_ERR_TIMEOUT;
        }
        clk->delay_ms(clk->ctx, 1);
    }
}

static bus_status_t read_header(journal_t *j, uint32_t slot, journal_header_t *h)
{
    return w25q_read(&j->flash, slot_address(slot), (uint8_t *)h, sizeof *h);
}

/* ------------------------------------------------------------ boot counter */
typedef struct {
    uint32_t highest;     /* largest valid number, 0 if none */
    uint32_t used;        /* entries up to the last one that is not blank */
    bool holds_highest;
} boot_sector_t;

static bus_status_t scan_boot_sector(journal_t *j, uint32_t address, boot_sector_t *out)
{
    *out = (boot_sector_t){ 0 };
    uint8_t chunk[W25Q_PAGE_SIZE];
    for (uint32_t offset = 0; offset < W25Q_SECTOR_SIZE; offset += sizeof chunk) {
        bus_status_t st = w25q_read(&j->flash, address + offset, chunk, sizeof chunk);
        if (st != BUS_OK) {
            return st;
        }
        for (uint32_t i = 0; i < sizeof chunk; i += BOOT_ENTRY_SIZE) {
            uint32_t value, inverse;
            memcpy(&value, &chunk[i], 4);
            memcpy(&inverse, &chunk[i + 4], 4);
            if (value == UINT32_MAX && inverse == UINT32_MAX) {
                continue;
            }
            out->used = (offset + i) / BOOT_ENTRY_SIZE + 1U;
            if (value == ~inverse && value > out->highest) {
                out->highest = value;
            }
        }
    }
    return BUS_OK;
}

/* Appends number highest + 1. The old sector is erased only when the other one
 * is full, so the newest number survives a power loss at any moment. */
static bus_status_t count_boot(journal_t *j)
{
    static const uint32_t address[2] = { JOURNAL_BOOT_SECTOR_A, JOURNAL_BOOT_SECTOR_B };
    boot_sector_t sector[2];
    for (int i = 0; i < 2; i++) {
        bus_status_t st = scan_boot_sector(j, address[i], &sector[i]);
        if (st != BUS_OK) {
            return st;
        }
    }
    int current = sector[1].highest > sector[0].highest ? 1 : 0;
    const uint32_t number = sector[current].highest + 1U;
    uint32_t index = sector[current].used;
    if (index >= BOOT_ENTRIES) {
        current = 1 - current;
        bus_status_t st = w25q_sector_erase(&j->flash, address[current]);
        if (st != BUS_OK) {
            return st;
        }
        index = 0;
    }
    const uint32_t entry[2] = { number, ~number };
    bus_status_t st = w25q_page_program(&j->flash, address[current] + index * BOOT_ENTRY_SIZE,
                                        (const uint8_t *)entry, sizeof entry);
    if (st == BUS_OK) {
        j->boot = number;
    }
    return st;
}

/* ------------------------------------------------------------------ writer */
static void prepare_next_slot(journal_t *j)
{
    j->state = JOURNAL_ERASE;
    j->step = 0;
}

static bus_status_t scan_slots(journal_t *j)
{
    uint32_t newest = 0;
    for (uint32_t slot = 0; slot < JOURNAL_SLOTS; slot++) {
        journal_header_t h;
        bus_status_t st = read_header(j, slot, &h);
        if (st != BUS_OK) {
            return st;
        }
        if (!header_valid(&h)) {
            continue;
        }
        j->valid |= 1UL << slot;
        if (h.seq >= newest) {
            newest = h.seq;
            j->next_slot = (slot + 1U) % JOURNAL_SLOTS;
            j->next_seq = h.seq + 1U;
        }
    }
    return BUS_OK;
}

bus_status_t journal_init(journal_t *j, const spi_dev_t *spi, const sys_clock_t *clk)
{
    memset(j, 0, sizeof *j);
    j->next_seq = 1;
    bus_status_t st = w25q_init(&j->flash, spi, clk);
    if (st == BUS_OK) {
        st = wait_ready(j);
    }
    if (st == BUS_OK) {
        st = scan_slots(j);
    }
    if (st == BUS_OK) {
        st = count_boot(j);
    }
    j->ok = st == BUS_OK;
    prepare_next_slot(j);
    return st;
}

bool journal_add(journal_t *j, const event_t *e, const uint8_t *image, size_t len)
{
    if (!j->ok || j->count == JOURNAL_PENDING || len > JOURNAL_IMAGE_MAX ||
        (image == NULL && len != 0U)) {
        j->dropped++;
        return false;
    }
    j->pending[(j->head + j->count) % JOURNAL_PENDING] =
        (journal_entry_t){ .event = *e, .image = image, .len = len };
    j->count++;
    return true;
}

static void build_header(journal_t *j, const journal_entry_t *p)
{
    j->header = (journal_header_t){
        .magic = MAGIC,
        .seq = j->next_seq,
        .type = (uint32_t)p->event.type,
        .boot = p->event.boot,
        .t_us_low = (uint32_t)p->event.t_us,
        .t_us_high = (uint32_t)(p->event.t_us >> 32),
        .value = p->event.value,
        .image_len = (uint32_t)p->len,
        .image_crc = crc32_update(0, p->image, p->len),
    };
    j->header.crc = header_crc(&j->header);
}

/* The record is complete: move on and make room for the next one. */
static void finish_record(journal_t *j)
{
    j->valid |= 1UL << j->next_slot;
    j->next_slot = (j->next_slot + 1U) % JOURNAL_SLOTS;
    j->next_seq++;
    j->head = (j->head + 1U) % JOURNAL_PENDING;
    j->count--;
    j->written++;
    prepare_next_slot(j);
}

/* The previous operation is confirmed: advance the state. */
static void complete_step(journal_t *j)
{
    j->in_flight = false;
    if (j->state == JOURNAL_ERASE) {
        if (++j->step == JOURNAL_SLOT_SECTORS) {
            j->state = JOURNAL_READY;
        }
    } else if (j->state == JOURNAL_IMAGE) {
        const size_t len = j->pending[j->head].len;
        j->step += W25Q_PAGE_SIZE;
        if (j->step >= len) {
            j->state = JOURNAL_HEADER;
        }
    } else if (j->state == JOURNAL_HEADER) {
        finish_record(j);
    }
}

static bus_status_t start_step(journal_t *j, bool *started)
{
    const uint32_t base = slot_address(j->next_slot);
    if (j->state == JOURNAL_READY) {
        if (j->count == 0U) {
            return BUS_OK;
        }
        build_header(j, &j->pending[j->head]);
        j->state = j->pending[j->head].len != 0U ? JOURNAL_IMAGE : JOURNAL_HEADER;
        j->step = 0;
    }
    bus_status_t st;
    if (j->state == JOURNAL_ERASE) {
        /* Sector 0 goes first: it takes the old record out of the journal. */
        st = w25q_start_sector_erase(&j->flash, base + j->step * W25Q_SECTOR_SIZE);
        if (st == BUS_OK) {
            j->valid &= ~(1UL << j->next_slot);
        }
    } else if (j->state == JOURNAL_IMAGE) {
        const journal_entry_t *p = &j->pending[j->head];
        size_t n = p->len - j->step;
        n = n > W25Q_PAGE_SIZE ? W25Q_PAGE_SIZE : n;
        st = w25q_start_page_program(&j->flash, base + W25Q_SECTOR_SIZE + j->step,
                                     p->image + j->step, n);
    } else {
        st = w25q_start_page_program(&j->flash, base, (const uint8_t *)&j->header,
                                     sizeof j->header);
    }
    j->in_flight = st == BUS_OK;
    *started = j->in_flight;
    return st;
}

/* A failed step leaves the slot in an unknown state: erase it again later. The
 * record stays queued. */
static void back_off(journal_t *j)
{
    j->errors++;
    j->in_flight = false;
    j->backing_off = true;
    j->retry_at_ms = j->flash.clk->now_ms(j->flash.clk->ctx) + JOURNAL_RETRY_MS;
    prepare_next_slot(j);
}

bool journal_task(journal_t *j)
{
    if (!j->ok) {
        return false;
    }
    if (j->backing_off) {
        if ((int32_t)(j->flash.clk->now_ms(j->flash.clk->ctx) - j->retry_at_ms) < 0) {
            return false;
        }
        j->backing_off = false;
    }
    if (j->in_flight) {
        bool busy = false;
        const bus_status_t st = w25q_busy(&j->flash, &busy);
        if (st != BUS_OK) {
            back_off(j);
            return false;
        }
        if (busy) {
            return true; /* the status read is bus time too */
        }
        complete_step(j);
    }
    bool started = false;
    const bus_status_t st = start_step(j, &started);
    if (st != BUS_OK && st != BUS_ERR_BUSY) {
        back_off(j);
    }
    return started;
}

bus_status_t journal_wait(journal_t *j)
{
    return j->ok && j->in_flight ? wait_ready(j) : BUS_OK;
}

bool journal_idle(const journal_t *j)
{
    return j->count == 0U && j->state == JOURNAL_READY && !j->in_flight;
}

bool journal_uses(const journal_t *j, const uint8_t *image)
{
    for (size_t i = 0; i < j->count; i++) {
        if (j->pending[(j->head + i) % JOURNAL_PENDING].image == image) {
            return true;
        }
    }
    return false;
}

/* ------------------------------------------------------------------ reader */
uint32_t journal_count(const journal_t *j)
{
    uint32_t n = 0;
    for (uint32_t bits = j->valid; bits != 0U; bits >>= 1) {
        n += bits & 1U;
    }
    return n;
}

bus_status_t journal_get(journal_t *j, uint32_t n, journal_record_t *out)
{
    if (!j->ok || out == NULL) {
        return BUS_ERR_PARAM;
    }
    /* Walk back from the slot before the next one: that is newest first. */
    uint32_t slot = j->next_slot;
    for (uint32_t i = 0; i < JOURNAL_SLOTS; i++) {
        slot = (slot + JOURNAL_SLOTS - 1U) % JOURNAL_SLOTS;
        if ((j->valid & (1UL << slot)) == 0U || n-- != 0U) {
            continue;
        }
        journal_header_t h;
        bus_status_t st = wait_ready(j);
        if (st == BUS_OK) {
            st = read_header(j, slot, &h);
        }
        if (st != BUS_OK) {
            return st;
        }
        if (!header_valid(&h)) {
            return BUS_ERR_DATA;
        }
        *out = (journal_record_t){
            .slot = slot,
            .seq = h.seq,
            .event = { .type = (event_type_t)h.type, .boot = h.boot,
                       .t_us = ((uint64_t)h.t_us_high << 32) | h.t_us_low, .value = h.value },
            .image_len = h.image_len,
            .image_crc = h.image_crc,
        };
        return BUS_OK;
    }
    return BUS_ERR_PARAM;
}

bus_status_t journal_read_image(journal_t *j, const journal_record_t *r, uint32_t offset,
                                uint8_t *buf, size_t len)
{
    if (!j->ok || r == NULL || offset > r->image_len || len > r->image_len - offset) {
        return BUS_ERR_PARAM;
    }
    bus_status_t st = wait_ready(j);
    if (st != BUS_OK) {
        return st;
    }
    return w25q_read(&j->flash, slot_address(r->slot) + W25Q_SECTOR_SIZE + offset, buf, len);
}
