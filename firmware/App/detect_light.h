/*
 * Light switched on (FR-08), from the automatic exposure of the camera. A pure
 * state machine over samples, like the other detectors.
 *
 * The sensor input is "darkness": exposure x gain, which the camera raises as
 * the scene gets darker. Measured on the stand (CLKRC 3): a dark room 252 000,
 * the room light 63 000 ... 100 000 (x2.5 ... x4 less), a torch at the lens
 * about 1 000; in the dark alone the automatic gain wanders by up to x1.5.
 */
#ifndef APP_DETECT_LIGHT_H
#define APP_DETECT_LIGHT_H

#include <stdbool.h>
#include <stdint.h>

#define LIGHT_REFERENCE_SAMPLES 3U /* averaged into the reference after arming   */
#define LIGHT_CONFIRM_SAMPLES   3U /* in a row above the limit: ignores a flash  */

typedef struct {
    uint64_t sum;       /* of the reference samples taken so far */
    uint32_t taken;
    uint32_t reference; /* darkness as armed                     */
    uint32_t over;      /* consecutive samples above the limit   */
    bool lit;
} light_t;

/*
 * The first samples give the reference. ratio_pct = reference / darkness in
 * percent: 100 = as armed, 200 = twice as bright. True once when it stays at or
 * above limit_pct for LIGHT_CONFIRM_SAMPLES samples in a row; the next event
 * needs the ratio to fall below 3/4 of the limit first (light off again).
 */
bool light_feed(light_t *l, uint32_t darkness, int32_t limit_pct, int32_t *ratio_pct);

#endif /* APP_DETECT_LIGHT_H */
