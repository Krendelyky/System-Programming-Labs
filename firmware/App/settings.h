/*
 * Settings that survive a power cycle (FR-11): configuration and the seal.
 *
 * Sealed, the device refuses to change mode, thresholds or to disarm until the
 * password is given. Only a hash of the password is stored; it keeps the
 * password out of a flash dump but is no protection against someone who can
 * rewrite the flash.
 */
#ifndef APP_SETTINGS_H
#define APP_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>

#include "config.h"
#include "w25q.h"

/* Two sectors written in turn: the previous copy survives a power loss. */
#define SETTINGS_SECTOR_A 0x3FB000UL
#define SETTINGS_SECTOR_B 0x3FC000UL

#define SETTINGS_PASSWORD_MIN 4U

typedef struct {
    config_t cfg;
    bool sealed;
    uint32_t seal_hash;
    uint32_t seq; /* of the stored copy, 0: never stored */
} settings_t;

typedef enum { SET_OK = 0, SET_SEALED, SET_UNKNOWN, SET_RANGE, SET_PASSWORD } set_status_t;

void settings_defaults(settings_t *s);

/* The newest valid copy, or the defaults if there is none. Blocks. */
bus_status_t settings_load(settings_t *s, const w25q_t *flash);

/* Erases the older sector and writes a new copy there. Blocks (tens of ms). */
bus_status_t settings_save(settings_t *s, const w25q_t *flash);

set_status_t settings_set_mode(settings_t *s, product_mode_t mode);
set_status_t settings_set_armed(settings_t *s, bool armed); /* arming is always allowed */
set_status_t settings_set_value(settings_t *s, const char *name, int32_t value);
set_status_t settings_seal(settings_t *s, const char *password);
set_status_t settings_unseal(settings_t *s, const char *password);

/* Threshold number index (0..): false past the last one. */
bool settings_value_at(const settings_t *s, size_t index, const char **name, int32_t *value);

const char *settings_status_str(set_status_t st);

#endif /* APP_SETTINGS_H */
