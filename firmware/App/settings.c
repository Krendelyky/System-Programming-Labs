#include "settings.h"

#include <string.h>

#include "crc32.h"

#define MAGIC 0x31474643UL /* "CFG1" */

#define VALUE_COUNT 11U

typedef struct {
    const char *name;
    size_t offset;
    int32_t min, max;
} value_info_t;

#define VALUE(field, lo, hi) { #field, offsetof(config_t, field), (lo), (hi) }

/* The order is the order in the stored record: only ever append. */
static const value_info_t values[VALUE_COUNT] = {
    VALUE(shock_mg, 1100, 13000),   VALUE(tilt_deg, 10, 170),
    VALUE(tilt_ms, 100, 60000),     VALUE(rotation_dps, 30, 850),
    VALUE(altitude_dm, 10, 1000),   VALUE(temp_min_dc, -400, 850),
    VALUE(temp_max_dc, -400, 850),  VALUE(temp_ms, 1000, 3600000),
    VALUE(vibration_mg, 10, 4000),  VALUE(door_mgauss, 20, 2000),
    VALUE(light_pct, 110, 10000),
};

typedef struct {
    uint32_t magic, seq, mode, armed, sealed, seal_hash;
    int32_t values[VALUE_COUNT];
    uint32_t crc;
} record_t;

static int32_t *field(config_t *cfg, size_t i)
{
    return (int32_t *)(void *)((char *)cfg + values[i].offset);
}

static int32_t field_value(const config_t *cfg, size_t i)
{
    int32_t v;
    memcpy(&v, (const char *)cfg + values[i].offset, sizeof v);
    return v;
}

void settings_defaults(settings_t *s)
{
    memset(s, 0, sizeof *s);
    s->cfg = config_default();
}

static bool read_record(const w25q_t *flash, uint32_t address, record_t *r, bus_status_t *st)
{
    *st = w25q_read(flash, address, (uint8_t *)r, sizeof *r);
    return *st == BUS_OK && r->magic == MAGIC &&
           r->crc == crc32_update(0, r, offsetof(record_t, crc));
}

bus_status_t settings_load(settings_t *s, const w25q_t *flash)
{
    settings_defaults(s);
    static const uint32_t address[2] = { SETTINGS_SECTOR_A, SETTINGS_SECTOR_B };
    for (int i = 0; i < 2; i++) {
        record_t r;
        bus_status_t st;
        const bool valid = read_record(flash, address[i], &r, &st);
        if (st != BUS_OK) {
            settings_defaults(s);
            s->locked = true;
            return st;
        }
        if (!valid || r.seq <= s->seq) {
            continue;
        }
        s->seq = r.seq;
        s->cfg.mode = r.mode == (uint32_t)MODE_SITE ? MODE_SITE : MODE_CARGO;
        s->cfg.armed = r.armed != 0U;
        s->sealed = r.sealed != 0U;
        s->seal_hash = r.seal_hash;
        for (size_t v = 0; v < VALUE_COUNT; v++) {
            *field(&s->cfg, v) = r.values[v];
        }
    }
    return BUS_OK;
}

bus_status_t settings_open(settings_t *s, w25q_t *flash, const spi_dev_t *spi,
                           const sys_clock_t *clk)
{
    const bus_status_t st = w25q_init(flash, spi, clk);
    if (st != BUS_OK) {
        settings_defaults(s);
        s->locked = true;
        return st;
    }
    return settings_load(s, flash);
}

bus_status_t settings_save(settings_t *s, const w25q_t *flash)
{
    if (s->locked) {
        return BUS_ERR_IO;
    }
    record_t r = {
        .magic = MAGIC,
        .seq = s->seq + 1U,
        .mode = (uint32_t)s->cfg.mode,
        .armed = s->cfg.armed,
        .sealed = s->sealed,
        .seal_hash = s->seal_hash,
    };
    for (size_t v = 0; v < VALUE_COUNT; v++) {
        r.values[v] = field_value(&s->cfg, v);
    }
    r.crc = crc32_update(0, &r, offsetof(record_t, crc));
    const uint32_t address = (r.seq & 1U) != 0U ? SETTINGS_SECTOR_A : SETTINGS_SECTOR_B;
    bus_status_t st = w25q_sector_erase(flash, address);
    if (st == BUS_OK) {
        st = w25q_page_program(flash, address, (const uint8_t *)&r, sizeof r);
    }
    if (st == BUS_OK) {
        s->seq = r.seq;
    }
    return st;
}

set_status_t settings_set_mode(settings_t *s, product_mode_t mode)
{
    if (s->locked) {
        return SET_UNAVAILABLE;
    }
    if (s->sealed) {
        return SET_SEALED;
    }
    s->cfg.mode = mode;
    return SET_OK;
}

set_status_t settings_set_armed(settings_t *s, bool armed)
{
    if (s->locked && !armed) {
        return SET_UNAVAILABLE;
    }
    if (s->sealed && !armed) {
        return SET_SEALED;
    }
    s->cfg.armed = armed;
    return SET_OK;
}

set_status_t settings_set_value(settings_t *s, const char *name, int32_t value)
{
    if (s->locked) {
        return SET_UNAVAILABLE;
    }
    if (s->sealed) {
        return SET_SEALED;
    }
    for (size_t i = 0; i < VALUE_COUNT; i++) {
        if (strcmp(name, values[i].name) != 0) {
            continue;
        }
        if (value < values[i].min || value > values[i].max) {
            return SET_RANGE;
        }
        config_t changed = s->cfg;
        *field(&changed, i) = value;
        if (changed.temp_min_dc >= changed.temp_max_dc) {
            return SET_RANGE;
        }
        s->cfg = changed;
        return SET_OK;
    }
    return SET_UNKNOWN;
}

/* FNV-1a. */
static uint32_t hash(const char *text)
{
    uint32_t h = 2166136261U;
    for (; *text != '\0'; text++) {
        h = (h ^ (uint8_t)*text) * 16777619U;
    }
    return h;
}

set_status_t settings_seal(settings_t *s, const char *password)
{
    if (s->locked) {
        return SET_UNAVAILABLE;
    }
    if (s->sealed) {
        return SET_SEALED;
    }
    if (strlen(password) < SETTINGS_PASSWORD_MIN) {
        return SET_PASSWORD;
    }
    s->seal_hash = hash(password);
    s->sealed = true;
    return SET_OK;
}

set_status_t settings_unseal(settings_t *s, const char *password)
{
    if (s->locked) {
        return SET_UNAVAILABLE;
    }
    if (!s->sealed) {
        return SET_NOT_SEALED; /* no password to check: do not report success */
    }
    if (hash(password) != s->seal_hash) {
        return SET_PASSWORD;
    }
    s->sealed = false;
    s->seal_hash = 0;
    return SET_OK;
}

bool settings_value_at(const settings_t *s, size_t index, const char **name, int32_t *value)
{
    if (index >= VALUE_COUNT) {
        return false;
    }
    *name = values[index].name;
    *value = field_value(&s->cfg, index);
    return true;
}

const char *settings_status_str(set_status_t st)
{
    static const char *const names[] = { "OK", "SEALED", "UNKNOWN", "RANGE", "PASSWORD",
                                         "UNAVAILABLE", "NOT_SEALED" };
    return names[st];
}
