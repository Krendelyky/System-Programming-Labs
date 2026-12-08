#include "fake_flash.h"

#include <string.h>

#define FRAME_MAX (4U + 4096U)

static uint8_t memory[FAKE_FLASH_SIZE];

static uint32_t address_of(const uint8_t *mosi)
{
    return ((uint32_t)mosi[1] << 16) | ((uint32_t)mosi[2] << 8) | mosi[3];
}

static void execute(fake_flash_t *f, const uint8_t *mosi, uint8_t *miso, size_t len)
{
    const uint8_t op = mosi[0];
    if (op == 0x05) {
        const uint8_t status = (uint8_t)((f->busy_left ? 0x01 : 0) | (f->wel ? 0x02 : 0));
        if (f->busy_left > 0U) {
            f->busy_left--;
        }
        memset(&miso[1], status, len - 1U);
        return;
    }
    if (f->busy_left > 0U) {
        f->violations++;
        return;
    }
    if (op == 0x9F) {
        static const uint8_t id[] = { 0xEF, 0x40, 0x16 };
        memcpy(&miso[1], id, len - 1U < 3U ? len - 1U : 3U);
    } else if (op == 0x06) {
        f->wel = true;
    } else if (op == 0x03) {
        const uint32_t a = address_of(mosi);
        for (size_t i = 4; i < len; i++) {
            miso[i] = memory[(a + i - 4U) % FAKE_FLASH_SIZE];
        }
    } else if (op == 0x02 || op == 0x20) {
        if (!f->wel) {
            f->violations++;
            return;
        }
        const uint32_t a = address_of(mosi);
        if (op == 0x20) {
            memset(&memory[a & ~0xFFFUL], 0xFF, 4096);
            f->erases++;
        } else {
            for (size_t i = 4; i < len; i++) {
                memory[(a & ~0xFFUL) | ((a + i - 4U) & 0xFFUL)] &= mosi[i];
            }
            f->programs++;
        }
        f->wel = false;
        f->busy_left = f->busy_polls;
    }
}

static bus_status_t transaction(void *ctx, const spi_seg_t *segs, size_t nseg)
{
    fake_flash_t *f = ctx;
    if (f->ops_until_failure == 0) {
        return BUS_ERR_IO;
    }
    if (f->ops_until_failure > 0) {
        f->ops_until_failure--;
    }
    static uint8_t mosi[FRAME_MAX], miso[FRAME_MAX];
    size_t len = 0;
    for (size_t s = 0; s < nseg; s++) {
        if (len + segs[s].len > FRAME_MAX) {
            return BUS_ERR_PARAM;
        }
        if (segs[s].tx != NULL) {
            memcpy(&mosi[len], segs[s].tx, segs[s].len);
        } else {
            memset(&mosi[len], 0xFF, segs[s].len);
        }
        len += segs[s].len;
    }
    memset(miso, 0xFF, len);
    execute(f, mosi, miso, len);
    size_t at = 0;
    for (size_t s = 0; s < nseg; s++) {
        if (segs[s].rx != NULL) {
            memcpy(segs[s].rx, &miso[at], segs[s].len);
        }
        at += segs[s].len;
    }
    return BUS_OK;
}

void fake_flash_power_cycle(fake_flash_t *f)
{
    f->wel = false;
    f->busy_left = 0;
    f->ops_until_failure = -1;
}

void fake_flash_init(fake_flash_t *f)
{
    memset(f, 0, sizeof *f);
    memset(memory, 0xFF, sizeof memory);
    f->dev = (spi_dev_t){ .transaction = transaction, .ctx = f };
    f->busy_polls = 2;
    f->ops_until_failure = -1;
}

uint8_t *fake_flash_memory(void)
{
    return memory;
}
