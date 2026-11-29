/* fopen/strtok_r are POSIX on the host. */
#define _POSIX_C_SOURCE 200809L

#include "capture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unity.h"

#ifndef CAPTURES_DIR
#error "CAPTURES_DIR must point to docs/captures (set in tests/Makefile)"
#endif

const char *capture_path(const char *name)
{
    static char path[512];
    (void)snprintf(path, sizeof path, "%s/%s", CAPTURES_DIR, name);
    return path;
}

static FILE *open_capture(const char *name)
{
    FILE *f = fopen(capture_path(name), "r");
    TEST_ASSERT_NOT_NULL_MESSAGE(f, capture_path(name));
    return f;
}

static void chomp(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r')) {
        s[--n] = '\0';
    }
}

/* ------------------------------------------------------------------- I2C */
static capture_i2c_phase_t *new_phase(capture_i2c_t *cap, bool repeated)
{
    TEST_ASSERT_TRUE_MESSAGE(cap->count < CAPTURE_MAX_PHASES, "too many I2C phases");
    capture_i2c_phase_t *p = &cap->phase[cap->count++];
    memset(p, 0, sizeof *p);
    p->repeated = repeated;
    return p;
}

static capture_i2c_phase_t *expect_phase(capture_i2c_t *cap, uint8_t addr, bool read)
{
    char msg[96];
    (void)snprintf(msg, sizeof msg, "driver did %s 0x%02X after the end of the capture",
                   read ? "read" : "write", addr);
    TEST_ASSERT_TRUE_MESSAGE(cap->next < cap->count, msg);
    capture_i2c_phase_t *p = &cap->phase[cap->next++];
    (void)snprintf(msg, sizeof msg, "I2C phase %zu: capture has %s 0x%02X, driver %s 0x%02X",
                   cap->next - 1, p->read ? "read" : "write", p->addr, read ? "read" : "write",
                   addr);
    TEST_ASSERT_TRUE_MESSAGE(p->addr == addr && p->read == read, msg);
    return p;
}

static bus_status_t replay_write(void *ctx, uint8_t addr, const uint8_t *tx, size_t n)
{
    capture_i2c_phase_t *p = expect_phase(ctx, addr, false);
    if (p->addr_nack) {
        return BUS_ERR_NACK;
    }
    TEST_ASSERT_EQUAL_MESSAGE(p->len, n, "I2C write length differs from the capture");
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(p->data, tx, n, "I2C write bytes differ from the capture");
    return BUS_OK;
}

static bus_status_t replay_read(void *ctx, uint8_t addr, uint8_t *rx, size_t n)
{
    capture_i2c_phase_t *p = expect_phase(ctx, addr, true);
    if (p->addr_nack) {
        return BUS_ERR_NACK;
    }
    TEST_ASSERT_EQUAL_MESSAGE(p->len, n, "I2C read length differs from the capture");
    memcpy(rx, p->data, n);
    return BUS_OK;
}

static bus_status_t replay_write_read(void *ctx, uint8_t addr, const uint8_t *tx, size_t ntx,
                                      uint8_t *rx, size_t nrx)
{
    capture_i2c_t *cap = ctx;
    bus_status_t st = replay_write(cap, addr, tx, ntx);
    if (st != BUS_OK) {
        return st;
    }
    TEST_ASSERT_TRUE_MESSAGE(cap->next < cap->count && cap->phase[cap->next].repeated,
                             "capture has no repeated START where the driver expects one");
    return replay_read(cap, addr, rx, nrx);
}

void capture_i2c_load(capture_i2c_t *cap, const char *name)
{
    memset(cap, 0, sizeof *cap);
    cap->bus = (i2c_bus_t){ .write = replay_write, .read = replay_read,
                            .write_read = replay_write_read, .ctx = cap };
    FILE *f = open_capture(name);
    char line[128];
    capture_i2c_phase_t *p = NULL;
    bool after_addr = false;
    unsigned v;
    while (fgets(line, sizeof line, f) != NULL) {
        chomp(line);
        if (strncmp(line, "i2c-1: ", 7) != 0) {
            continue;
        }
        const char *a = line + 7;
        if (strcmp(a, "Start") == 0 || strcmp(a, "Start repeat") == 0) {
            p = new_phase(cap, a[5] == ' ');
            after_addr = false;
        } else if (p != NULL && sscanf(a, "Address write: %x", &v) == 1) {
            p->addr = (uint8_t)v;
            p->read = false;
            after_addr = true;
        } else if (p != NULL && sscanf(a, "Address read: %x", &v) == 1) {
            p->addr = (uint8_t)v;
            p->read = true;
            after_addr = true;
        } else if (p != NULL && (sscanf(a, "Data write: %x", &v) == 1 ||
                                 sscanf(a, "Data read: %x", &v) == 1)) {
            TEST_ASSERT_TRUE_MESSAGE(p->len < CAPTURE_DATA, "I2C phase too long");
            p->data[p->len++] = (uint8_t)v;
            after_addr = false;
        } else if (p != NULL && strcmp(a, "NACK") == 0 && after_addr) {
            p->addr_nack = true;
            after_addr = false;
        } else if (strcmp(a, "ACK") == 0) {
            after_addr = false;
        }
    }
    fclose(f);
    TEST_ASSERT_TRUE_MESSAGE(cap->count > 0, "no I2C phases in the capture");
}

void capture_i2c_done(const capture_i2c_t *cap)
{
    TEST_ASSERT_EQUAL_MESSAGE(cap->count, cap->next, "driver skipped captured I2C phases");
}

/* ------------------------------------------------------------------- SPI */
static size_t parse_bytes(const char *s, uint8_t *out)
{
    size_t n = 0;
    char *end;
    for (;;) {
        unsigned long v = strtoul(s, &end, 16);
        if (end == s) {
            return n;
        }
        TEST_ASSERT_TRUE_MESSAGE(n < CAPTURE_DATA, "SPI frame too long");
        out[n++] = (uint8_t)v;
        s = end;
    }
}

static const capture_spi_frame_t *next_frame(capture_spi_t *cap)
{
    while (cap->next < cap->count) {
        const capture_spi_frame_t *fr = &cap->frame[cap->next++];
        if (!(cap->model_status && fr->mosi[0] == 0x05U)) {
            return fr;
        }
    }
    TEST_FAIL_MESSAGE("driver sent an SPI frame after the end of the capture");
    return NULL;
}

static bus_status_t replay_transaction(void *ctx, const spi_seg_t *segs, size_t nseg)
{
    capture_spi_t *cap = ctx;
    const uint8_t cmd = segs[0].tx != NULL ? segs[0].tx[0] : 0xFFU;

    if (cap->model_status && cmd == 0x05U) {
        for (size_t s = 1; s < nseg; s++) {
            if (segs[s].rx != NULL) {
                memset(segs[s].rx, cap->wel ? 0x02 : 0x00, segs[s].len);
            }
        }
        return BUS_OK;
    }
    if (cmd == 0x06U) {
        cap->wel = true;
    } else if (cmd == 0x02U || cmd == 0x20U) {
        cap->wel = false;
    }

    const capture_spi_frame_t *fr = next_frame(cap);
    size_t pos = 0;
    for (size_t s = 0; s < nseg; s++) {
        TEST_ASSERT_TRUE_MESSAGE(pos + segs[s].len <= fr->len, "SPI frame longer than captured");
        if (segs[s].tx != NULL) {
            /* Dummy bytes (tx == NULL) are not compared: the bring-up code
             * clocked out 0x00, the contract says 0xFF. */
            TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(&fr->mosi[pos], segs[s].tx, segs[s].len,
                                                 "SPI MOSI differs from the capture");
        }
        if (segs[s].rx != NULL) {
            memcpy(segs[s].rx, &fr->miso[pos], segs[s].len);
        }
        pos += segs[s].len;
    }
    TEST_ASSERT_EQUAL_MESSAGE(fr->len, pos, "SPI frame shorter than captured");
    return BUS_OK;
}

void capture_spi_load(capture_spi_t *cap, const char *name)
{
    memset(cap, 0, sizeof *cap);
    cap->dev = (spi_dev_t){ .transaction = replay_transaction, .ctx = cap };
    FILE *f = open_capture(name);
    char line[256];
    bool have_miso = false;
    uint8_t miso[CAPTURE_DATA];
    size_t miso_len = 0;
    while (fgets(line, sizeof line, f) != NULL) {
        chomp(line);
        if (strncmp(line, "spi-1: ", 7) != 0) {
            continue;
        }
        if (!have_miso) {
            miso_len = parse_bytes(line + 7, miso);
            have_miso = true;
            continue;
        }
        TEST_ASSERT_TRUE_MESSAGE(cap->count < CAPTURE_MAX_FRAMES, "too many SPI frames");
        capture_spi_frame_t *fr = &cap->frame[cap->count++];
        fr->len = parse_bytes(line + 7, fr->mosi);
        TEST_ASSERT_EQUAL_MESSAGE(miso_len, fr->len, "MISO and MOSI lines differ in length");
        memcpy(fr->miso, miso, miso_len);
        have_miso = false;
    }
    fclose(f);
    TEST_ASSERT_FALSE_MESSAGE(have_miso, "odd number of SPI lines");
    TEST_ASSERT_TRUE_MESSAGE(cap->count > 0, "no SPI frames in the capture");
}

void capture_spi_done(const capture_spi_t *cap)
{
    for (size_t i = cap->next; i < cap->count; i++) {
        TEST_ASSERT_TRUE_MESSAGE(cap->model_status && cap->frame[i].mosi[0] == 0x05U,
                                 "driver skipped captured SPI frames");
    }
}

/* ------------------------------------------------------------- .md values */
void capture_md_value(const char *name, const char *key, char *out, size_t size)
{
    FILE *f = open_capture(name);
    char line[512];
    bool found = false;
    while (!found && fgets(line, sizeof line, f) != NULL) {
        const char *at = strstr(line, key);
        if (at == NULL) {
            continue;
        }
        at += strlen(key);
        size_t n = strcspn(at, " `;,\r\n");
        TEST_ASSERT_TRUE_MESSAGE(n < size, "value too long");
        memcpy(out, at, n);
        out[n] = '\0';
        found = true;
    }
    fclose(f);
    TEST_ASSERT_TRUE_MESSAGE(found, key);
}

size_t capture_hex(const char *hex, uint8_t *out, size_t max)
{
    size_t n = 0;
    while (hex[0] != '\0' && hex[1] != '\0' && n < max) {
        char byte[3] = { hex[0], hex[1], '\0' };
        out[n++] = (uint8_t)strtoul(byte, NULL, 16);
        hex += 2;
    }
    return n;
}
