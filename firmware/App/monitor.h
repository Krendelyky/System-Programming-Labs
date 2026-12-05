/*
 * Feeds every new sensor sample to the detectors of the selected mode and puts
 * the incidents into the event queue.
 */
#ifndef APP_MONITOR_H
#define APP_MONITOR_H

#include "config.h"
#include "detect_env.h"
#include "detect_motion.h"
#include "detect_site.h"
#include "events.h"
#include "sensors.h"

typedef struct {
    const config_t *cfg;
    events_t *events;
    uint32_t seen_accel, seen_rate, seen_mag, seen_air; /* samples already processed */
    peak_t shock, rotation;
    tilt_t tilt;
    altitude_t altitude;
    corridor_t temperature;
    vibration_t vibration;
    door_t door;
} monitor_t;

void monitor_init(monitor_t *m, const config_t *cfg, events_t *events);

/* Forgets the detector state and the armed pose; call on arming and mode change. */
void monitor_reset(monitor_t *m);

/* True if a new sample was evaluated. Disarmed: samples are ignored. */
bool monitor_run(monitor_t *m, const sensors_t *s, uint64_t now_us);

#endif /* APP_MONITOR_H */
