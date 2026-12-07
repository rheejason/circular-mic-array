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
 * Motion: each LED fades toward its brightness in the hill at the newest followed estimate (talker.c, up to
 *   ~10 per second). A small move (a talker shifting, DOA jitter) slides the hill; a big jump (the other side of the
 *   table talks) fades the old spot out while the new one fades in, instead of sweeping round the ring.
 *   Every LED fades the same way, so the total light stays at 2 LEDs' worth through any change. The whole
 *   ring fades out once nobody has talked for LED_HOLD_MS; when it is dark, a new talker appears in place.
 */
#include <math.h>
#include "led_ring.h"
#include "array_config.h"
#include "main.h"
#include "tlc59116.h"

/* Tunables: change these after looking at it in the enclosure */
#define LED_HALF_WIDTH_DEG  45.0f   // hill reaches 0 this far from the talker. Keep a multiple of 11.25, >= 22.5
#define LED_MAX_DUTY        255.0f  // centre brightness at full level (0..255); lower it if it glares
#define LED_MOVE_MS         120.0f  // time constant of each LED fading to its new brightness (moves and switches)
#define LED_FADE_IN_MS      150.0f  // dark -> full
#define LED_HOLD_MS         1000U   // keep showing the last angle this long after the last speech update
#define LED_FADE_OUT_MS     700.0f  // full -> dark
#define LED_GAMMA           2.2f    // eye response: level 0.5 looks half as bright at duty 0.5^2.2 = 22%
#define LED_FRAME_MS        20U     // redraw every 20 ms (50 Hz)
#define LED_INIT_TRIES      3U
#define LED_BOOT_SPIN_MS    1000U   // one turn of the hill at power-up: shows the firmware is running

#define PI_F                3.14159265f
#define LED_SPACING_DEG     (360.0f / (float)TLC59116_NUM_LEDS)   // 22.5

extern I2C_HandleTypeDef hi2c1;

/* Debug values and test knobs */
volatile float    g_led_test_az = -1.0f;
volatile float    g_led_spin_dps;
volatile float    g_led_target_az;
volatile float    g_led_level;
volatile uint32_t g_led_i2c_errors;

static uint32_t ready;              // 1 once the LED chip answered
static float    target_az;          // latest talker angle (deg, DOA frame)
static float    lin[TLC59116_NUM_LEDS];     // each LED's brightness in the shape now, linear light 0..1
static uint32_t last_talk_ms;       // HAL tick of the last update that passed the speech gate
static uint32_t have_talked;
static uint32_t last_draw_ms;
static uint32_t boot_ms;            // HAL tick when led_ring_init ran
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
    boot_ms = HAL_GetTick();
    last_draw_ms = boot_ms;
}

void led_ring_update(float az_deg, uint32_t talking)
{
    if (!talking) {
        return;                     // keep the last angle; the hold timer decides when to fade
    }
    target_az = az_deg;
    last_talk_ms = HAL_GetTick();
    have_talked = 1U;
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
    uint32_t snap = (g_led_level < 0.02f);      // dark: a new talker appears in place
    if (now - boot_ms < LED_BOOT_SPIN_MS) {
        target_az = 360.0f * (float)(now - boot_ms) / (float)LED_BOOT_SPIN_MS;
        snap = 1U;
        on = 1U;
    } else if (spin != 0.0f) {
        target_az = wrap_360(target_az + spin * dt * 0.001f);
        snap = 1U;                              // follow exactly, so the sweep shows the shape at every offset
        on = 1U;
    } else if (test >= 0.0f) {
        target_az = wrap_360(test);             // changing it by hand shows the fades
        on = 1U;
    } else {
        on = have_talked && (now - last_talk_ms < LED_HOLD_MS);
    }
    g_led_target_az = target_az;

    // 2. Each LED fades toward its brightness in the hill at the target
    float a = snap ? 1.0f : 1.0f - expf(-dt / LED_MOVE_MS);
    for (uint32_t k = 0; k < TLC59116_NUM_LEDS; k++) {
        lin[k] += (hill(wrap_180(led_az[k] - target_az)) - lin[k]) * a;
    }

    // 3. Fade level (perceptual 0..1, straight-line ramps)
    float level = g_led_level;
    level += on ? (dt / LED_FADE_IN_MS) : -(dt / LED_FADE_OUT_MS);
    level = (level > 1.0f) ? 1.0f : (level < 0.0f) ? 0.0f : level;
    g_led_level = level;
    float peak = LED_MAX_DUTY * powf(level, LED_GAMMA);

    // 4. Draw in linear light, write only if something changed
    uint8_t pwm[TLC59116_NUM_LEDS];
    uint32_t changed = 0U;
    for (uint32_t k = 0; k < TLC59116_NUM_LEDS; k++) {
        float b = peak * lin[k];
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
