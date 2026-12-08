#include "monitor.h"

#include <string.h>

void monitor_reset(monitor_t *m)
{
    memset(&m->shock, 0, sizeof m->shock);
    memset(&m->rotation, 0, sizeof m->rotation);
    memset(&m->tilt, 0, sizeof m->tilt);
    memset(&m->altitude, 0, sizeof m->altitude);
    memset(&m->temperature, 0, sizeof m->temperature);
    memset(&m->vibration, 0, sizeof m->vibration);
    memset(&m->door, 0, sizeof m->door);
    memset(&m->light_on, 0, sizeof m->light_on);
}

void monitor_init(monitor_t *m, const config_t *cfg, events_t *events)
{
    memset(m, 0, sizeof *m);
    m->cfg = cfg;
    m->events = events;
}

/* True once per new sample. */
static bool fresh(uint32_t *seen, uint32_t count)
{
    if (*seen == count) {
        return false;
    }
    *seen = count;
    return true;
}

static void on_accel(monitor_t *m, const vec3_t *a, uint64_t now_us)
{
    const uint32_t now_ms = (uint32_t)(now_us / 1000U);
    int32_t value = 0;
    if (m->cfg->mode == MODE_SITE) {
        if (vibration_feed(&m->vibration, a, m->cfg->vibration_mg, now_ms, &value)) {
            (void)events_push(m->events, EVENT_VIBRATION, now_us, value);
        }
        return;
    }
    if (peak_feed(&m->shock, (int32_t)vec3_norm(a), m->cfg->shock_mg, now_ms, &value)) {
        (void)events_push(m->events, EVENT_SHOCK, now_us, value);
    }
    if (tilt_feed(&m->tilt, a, m->cfg->tilt_deg, (uint32_t)m->cfg->tilt_ms, now_ms, &value)) {
        (void)events_push(m->events, EVENT_TILT, now_us, value);
    }
}

static void on_rate(monitor_t *m, const vec3_t *w_mdps, uint64_t now_us)
{
    int32_t value = 0;
    if (m->cfg->mode != MODE_CARGO) {
        return;
    }
    if (peak_feed(&m->rotation, (int32_t)(vec3_norm(w_mdps) / 1000U), m->cfg->rotation_dps,
                  (uint32_t)(now_us / 1000U), &value)) {
        (void)events_push(m->events, EVENT_ROTATION, now_us, value);
    }
}

static void on_mag(monitor_t *m, const vec3_t *field, uint64_t now_us)
{
    int32_t change = 0;
    if (m->cfg->mode == MODE_SITE &&
        door_feed(&m->door, field, m->cfg->door_mgauss, &change)) {
        (void)events_push(m->events, EVENT_DOOR, now_us, change);
    }
}

static void on_light(monitor_t *m, uint32_t darkness, uint64_t now_us)
{
    int32_t ratio = 0;
    if (m->cfg->mode == MODE_SITE && light_feed(&m->light_on, darkness, m->cfg->light_pct, &ratio)) {
        (void)events_push(m->events, EVENT_LIGHT, now_us, ratio);
    }
}

static void on_air(monitor_t *m, const bmp180_data_t *air, uint64_t now_us)
{
    const uint32_t now_ms = (uint32_t)(now_us / 1000U);
    int32_t change = 0;
    if (m->cfg->mode != MODE_CARGO) {
        return;
    }
    if (altitude_feed(&m->altitude, air->pressure_pa, m->cfg->altitude_dm, now_ms, &change)) {
        (void)events_push(m->events, EVENT_ALTITUDE, now_us, change);
    }
    if (corridor_feed(&m->temperature, air->temperature_dc, m->cfg->temp_min_dc,
                      m->cfg->temp_max_dc, (uint32_t)m->cfg->temp_ms, now_ms)) {
        (void)events_push(m->events, EVENT_TEMPERATURE, now_us, air->temperature_dc);
    }
}

bool monitor_run(monitor_t *m, const sensors_t *s, uint64_t now_us)
{
    const bool accel = fresh(&m->seen_accel, s->accel_count);
    const bool rate = fresh(&m->seen_rate, s->rate_count);
    const bool mag = fresh(&m->seen_mag, s->mag_count);
    const bool air = fresh(&m->seen_air, s->air_count);
    const bool light = m->light != NULL && fresh(&m->seen_light, m->light->count);
    if (!m->cfg->armed) {
        monitor_reset(m);
        return false;
    }
    if (accel) {
        on_accel(m, &s->accel_mg, now_us);
    }
    if (rate) {
        on_rate(m, &s->rate_mdps, now_us);
    }
    if (mag) {
        on_mag(m, &s->mag_mgauss, now_us);
    }
    if (air) {
        on_air(m, &s->air, now_us);
    }
    if (light) {
        on_light(m, m->light->darkness, now_us);
    }
    return accel || rate || mag || air || light;
}
