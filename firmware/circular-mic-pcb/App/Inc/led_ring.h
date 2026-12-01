/*
 * led_ring.h: shows the talker's direction on the 16-LED ring as a soft hill of light
 */
#ifndef LED_RING_H
#define LED_RING_H

#include <stdint.h>

void led_ring_init(void);                           // once at start-up; a missing LED chip is counted, not fatal
void led_ring_update(float az_deg, uint32_t talking); // on every new DOA estimate (az in the DOA frame, CCW from mic 0)
void led_ring_task(void);                           // every main loop pass; redraws at 50 Hz

/* Debug values and test knobs (Live Expressions) */
extern volatile float    g_led_test_az;     // set to 0..360 to show a fixed angle (no talking needed); -1 = off
extern volatile float    g_led_spin_dps;    // set to e.g. 20 to sweep the hill around slowly (deg/s); 0 = off
extern volatile float    g_led_shown_az;    // angle the hill is drawn at right now
extern volatile float    g_led_level;       // 0..1, how far faded in
extern volatile uint32_t g_led_i2c_errors;  // failed LED writes (should stay 0)

#endif /* LED_RING_H */
