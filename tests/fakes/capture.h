/*
 * Test vectors from logic analyzer captures (LR2 task 4.6).
 *
 * Reads the sigrok-cli text exports in docs/captures/<name>.txt and replays them as
 * a bus: the driver must put the same frames on the bus as the stand did, and
 * gets back exactly the bytes the analyzer saw. Expected values come from the
 * UART log quoted in the matching docs/captures/<name>.md.
 */
#ifndef CAPTURE_H
#define CAPTURE_H

#include <stdbool.h>

#include "bus.h"

#define CAPTURE_MAX_PHASES 64
#define CAPTURE_MAX_FRAMES 1400
#define CAPTURE_DATA       32

/* One I2C phase: START (or repeated START) .. next START/STOP. */
typedef struct {
    uint8_t addr;
    bool read;
    bool repeated;  /* began with a repeated START */
    bool addr_nack; /* address byte was not acknowledged */
    size_t len;
    uint8_t data[CAPTURE_DATA];
} capture_i2c_phase_t;

typedef struct {
    i2c_bus_t bus; /* strict replay of the phases below */
    capture_i2c_phase_t phase[CAPTURE_MAX_PHASES];
    size_t count;
    size_t next;
} capture_i2c_t;

/* One SPI chip-select frame. */
typedef struct {
    size_t len;
    uint8_t mosi[CAPTURE_DATA];
    uint8_t miso[CAPTURE_DATA];
} capture_spi_frame_t;

typedef struct {
    spi_dev_t dev;
    capture_spi_frame_t frame[CAPTURE_MAX_FRAMES];
    size_t count;
    size_t next;
    /* true: READ STATUS (0x05) frames are answered by a model (WEL after WREN,
     * never busy) instead of the capture, and skipped in the capture. The
     * driver polls status at other moments than the bring-up code did. */
    bool model_status;
    bool wel;
} capture_spi_t;

/* Full path of docs/captures/<name>. */
const char *capture_path(const char *name);

/* Parse "i2c-1: ..." lines of a sigrok i2c decoder export. */
void capture_i2c_load(capture_i2c_t *cap, const char *name);

/* Parse "spi-1: ..." lines (MISO line, then MOSI line, per CS frame). */
void capture_spi_load(capture_spi_t *cap, const char *name);

/* Fails the test unless the driver used every captured phase / frame. */
void capture_i2c_done(const capture_i2c_t *cap);
void capture_spi_done(const capture_spi_t *cap);

/*
 * Finds key in the .md file and copies the value after it (up to a space,
 * backtick, ';' or ',') into out. Fails the test if the key is missing.
 * Example: capture_md_value("spi_w25q32_jedec.md", "jedec=", buf, sizeof buf).
 */
void capture_md_value(const char *name, const char *key, char *out, size_t size);

/* "2330FB..." -> bytes. Returns the number of bytes. */
size_t capture_hex(const char *hex, uint8_t *out, size_t max);

#endif /* CAPTURE_H */
