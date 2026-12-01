/*
 * led_ring.c: shows the talker's direction on the 16-LED ring as a soft hill of light
 *
 * Shape: each LED's brightness is cos^2 of its distance from the talker, reaching 0 at LED_HALF_WIDTH_DEG.
 *   With 45 deg (two LED spacings) a talker right on an LED lights 3 LEDs (50% 100% 50%) and a talker
 *   halfway between two LEDs lights 4 (15% 85% 85% 15%).
 *
 * Why cos^2, computed in linear light: behind a diffuser the light of neighbouring LEDs simply adds up.
 *   Sampled at any offset, a cos^2 hill whose full width is a whole number of LED spacings always adds up to
 *   the same total light (2 LEDs' worth here), and its centre of light is within 0.5 deg of the talker. So the
 *   hill looks the same on an LED and between LEDs, and slides smoothly instead of stepping.
 *   (Simulated through a blur of ~10-15 deg: the seen profile on-LED vs between differs by 2-16%; a
 *   straight-line hill differs by 12-26%.) The TLC59116 output is constant current with PWM, so duty = light.
 *
 * Perceptual brightness: gamma is applied only to the overall fade level, never per LED. Applying it per
 *   LED would bend the shape and the hill would pulse brighter/dimmer as it moves between LEDs.
 *
 * Motion: the drawn angle glides toward each new estimate (~10 per second from the DOA) so it doesn't jump,
 *   and the whole hill fades out once nobody has talked for LED_HOLD_MS. When it is dark, a new talker
 *   appears in place instead of sliding in from the old spot.
 */
#include <math.h>
#include "led_ring.h"
#include "array_config.h"
#include "main.h"
#include "tlc59116.h"

/* Tunables: change these after looking at it in the enclosure */
#define LED_HALF_WIDTH_DEG  45.0f   // hill reaches 0 this far from the talker. Keep a multiple of 11.25, >= 22.5
#define LED_MAX_DUTY        255.0f  // centre brightness at full level (0..255); lower it if it glares
#define LED_GLIDE_MS        120.0f  // time constant of the hill sliding to a new angle
#define LED_FADE_IN_MS      150.0f  // dark -> full
#define LED_HOLD_MS         1000U   // keep showing the last angle this long after the last speech update
#define LED_FADE_OUT_MS     700.0f  // full -> dark
#define LED_GAMMA           2.2f    // eye response: level 0.5 looks half as bright at duty 0.5^2.2 = 22%
#define LED_FRAME_MS        20U     // redraw every 20 ms (50 Hz)
#define LED_INIT_TRIES      3U

#define PI_F                3.14159265f
#define LED_SPACING_DEG     (360.0f / (float)TLC59116_NUM_LEDS)   // 22.5

extern I2C_HandleTypeDef hi2c1;

/* Debug values and test knobs */
volatile float    g_led_test_az = -1.0f;
volatile float    g_led_spin_dps;
volatile float    g_led_shown_az;
volatile float    g_led_level;
volatile uint32_t g_led_i2c_errors;

static uint32_t ready;              // 1 once the LED chip answered
static float    target_az;          // latest talker angle (deg, DOA frame)
static uint32_t last_talk_ms;       // HAL tick of the last update that passed the speech gate
static uint32_t have_talked;
static uint32_t last_draw_ms;
static uint8_t  pwm_now[TLC59116_NUM_LEDS];
static float    led_az[TLC59116_NUM_LEDS];  // where each LED sits, in the DOA frame (CCW from mic 0)


/* Private functions */

// Angle difference folded into -180..+180
static float wrap_180(float d)
{
    while (d > 180.0f) {
        d -= 360.0f;
    }
    while (d < -180.0f) {
        d += 360.0f;
    }
    return d;
}

static float wrap_360(float a)
{
    a = fmodf(a, 360.0f);
    if (a < 0.0f) {
        a += 360.0f;
    }
    return (a >= 360.0f) ? 0.0f : a;   // -0.00001 + 360 rounds to 360.0 in float
}

// Brightness 0..1 of an LED that is d degrees from the hill's centre
static float hill(float d)
{
    d = fabsf(d);
    if (d >= LED_HALF_WIDTH_DEG) {
        return 0.0f;
    }
    float c = cosf(0.5f * PI_F * d / LED_HALF_WIDTH_DEG);
    return c * c;
}


/* Public functions */

void led_ring_init(void)
{
    // LED k sits halfway between two mics. Component side up: OUTk at 281.25 + 22.5k deg CCW from MK3.
    // Board flipped (mirrored left-to-right): 258.75 - 22.5k deg. Both are in the DOA frame (mic 0 at 0 deg).
    for (uint32_t k = 0; k < TLC59116_NUM_LEDS; k++) {
#if BOARD_FLIPPED
        led_az[k] = wrap_360(258.75f - LED_SPACING_DEG * (float)k);
#else
        led_az[k] = wrap_360(281.25f + LED_SPACING_DEG * (float)k);
#endif
    }

    for (uint32_t i = 0; i < LED_INIT_TRIES && !ready; i++) {
        if (tlc59116_init(&hi2c1) == HAL_OK) {
            ready = 1U;
        } else {
            g_led_i2c_errors++;
            HAL_Delay(10);
        }
    }
    last_draw_ms = HAL_GetTick();
}

void led_ring_update(float az_deg, uint32_t talking)
{
    if (!talking) {
        return;                     // keep the last angle; the hold timer decides when to fade
    }
    target_az = az_deg;
    last_talk_ms = HAL_GetTick();
    have_talked = 1U;
    if (g_led_level < 0.02f) {
        g_led_shown_az = az_deg;    // dark: appear in place instead of sliding in
    }
}

void led_ring_task(void)
{
    uint32_t now = HAL_GetTick();
    uint32_t dt_ms = now - last_draw_ms;
    if (!ready || dt_ms < LED_FRAME_MS) {
        return;
    }
    last_draw_ms = now;
    float dt = (float)dt_ms;

    // 1. Where to point and whether to be lit. Test knobs override the DOA.
    float test = g_led_test_az;
    float spin = g_led_spin_dps;
    uint32_t on;
    if (spin != 0.0f) {
        target_az = wrap_360(target_az + spin * dt * 0.001f);
        g_led_shown_az = target_az;             // follow exactly, so the sweep shows the shape at every offset
        on = 1U;
    } else if (test >= 0.0f) {
        target_az = wrap_360(test);
        on = 1U;
    } else {
        on = have_talked && (now - last_talk_ms < LED_HOLD_MS);
    }

    // 2. Glide toward the target along the shorter way round
    float shown = g_led_shown_az;
    shown += wrap_180(target_az - shown) * (1.0f - expf(-dt / LED_GLIDE_MS));
    shown = wrap_360(shown);
    g_led_shown_az = shown;

    // 3. Fade level (perceptual 0..1, straight-line ramps)
    float level = g_led_level;
    level += on ? (dt / LED_FADE_IN_MS) : -(dt / LED_FADE_OUT_MS);
    level = (level > 1.0f) ? 1.0f : (level < 0.0f) ? 0.0f : level;
    g_led_level = level;
    float peak = LED_MAX_DUTY * powf(level, LED_GAMMA);

    // 4. Draw the hill in linear light, write only if something changed
    uint8_t pwm[TLC59116_NUM_LEDS];
    uint32_t changed = 0U;
    for (uint32_t k = 0; k < TLC59116_NUM_LEDS; k++) {
        float b = peak * hill(wrap_180(led_az[k] - shown));
        pwm[k] = (uint8_t)(b + 0.5f);
        changed |= (pwm[k] != pwm_now[k]);
    }
    if (changed) {
        if (tlc59116_set_many(&hi2c1, pwm) == HAL_OK) {
            for (uint32_t k = 0; k < TLC59116_NUM_LEDS; k++) {
                pwm_now[k] = pwm[k];
            }
        } else {
            g_led_i2c_errors++;
        }
    }
}
