/*
 * run_leds.c: runs the board's LED ring code (App/Src/talker.c and led_ring.c, unchanged) on a PC through a
 * scripted conversation and prints what each LED shows, every 20 ms, for led_preview.html.
 *
 *   ./run_leds > leds.csv           as the board runs
 *   ./run_leds every > every.csv    talker.c's stray rule off (g_talker_need_two = 0), to compare
 *
 * The DOA is faked: an estimate every 96 ms (DOA_K frames, as doa.c) with +-6 deg of jitter while someone
 * talks, "not valid" otherwise. STRAY_PCT of the estimates while someone talks point somewhere random (a
 * reflection or a side peak), two people talking at once give alternating estimates, and a click gives one
 * estimate that passes both the DOA gate and the VAD. Edit the script below to try other conversations.
 */
#include <math.h>
#include <stdio.h>
#include "array_config.h"
#include "led_ring.h"
#include "talker.h"
#include "tlc59116.h"

// Someone talks from t0 to t1 (s), moving from az0 to az1 (deg); a second talker at az2 at the same time, -1 = none
typedef struct { float t0, t1, az0, az1, az2; } talk_t;

static const talk_t script[] = {
    { 1.5f,  4.0f,  30.0f,  30.0f, -1.0f},  // A
    { 4.0f,  5.5f, 210.0f, 210.0f, -1.0f},  // B, straight across the table
    { 5.5f,  7.0f,  30.0f,  30.0f, -1.0f},  // A
    { 7.0f,  8.5f, 210.0f, 210.0f, -1.0f},  // B
    { 9.0f, 10.5f,  30.0f,  30.0f, -1.0f},  // A after a 0.5 s pause (a click at 8.75 s)
    {10.5f, 12.0f, 120.0f, 120.0f, -1.0f},  // C, a quarter turn from A
    {12.0f, 15.0f, 120.0f, 200.0f, -1.0f},  // C walks round the table
    {15.0f, 17.0f,  30.0f,  30.0f, 210.0f}, // A and B talk at once
};
static const float clicks[][2] = { {8.75f, 300.0f}, {18.5f, 300.0f} };   // time (s), direction (deg)
#define END_MS      20000U
#define DOA_MS      ((float)(DOA_K * FRAME_LEN) * 1000.0f / (float)FS_HZ)
#define JITTER_DEG  6.0f
#define STRAY_PCT   15U

uint32_t stub_tick_ms;
I2C_HandleTypeDef hi2c1;
static uint8_t leds[TLC59116_NUM_LEDS];

HAL_StatusTypeDef tlc59116_init(I2C_HandleTypeDef *hi2c)
{
    (void)hi2c;
    return HAL_OK;
}

HAL_StatusTypeDef tlc59116_set_many(I2C_HandleTypeDef *hi2c, const uint8_t brightness[TLC59116_NUM_LEDS])
{
    (void)hi2c;
    for (uint32_t k = 0; k < TLC59116_NUM_LEDS; k++) {
        leds[k] = brightness[k];
    }
    return HAL_OK;
}

// The talker's true angle at time t, or -1 if nobody talks; *az2 = a second talker at the same time, or -1
static float talker_az(float t, float *az2)
{
    *az2 = -1.0f;
    for (uint32_t i = 0; i < sizeof script / sizeof script[0]; i++) {
        if (t >= script[i].t0 && t < script[i].t1) {
            float x = (t - script[i].t0) / (script[i].t1 - script[i].t0);
            *az2 = script[i].az2;
            return script[i].az0 + x * (script[i].az1 - script[i].az0);
        }
    }
    return -1.0f;
}

static float uniform(void)                  // 0..1, same sequence every run
{
    static uint32_t s = 12345U;
    s = s * 1664525U + 1013904223U;
    return (float)(s >> 8) / 16777216.0f;
}

// One fake DOA estimate at time t (s). Returns its angle; *valid = it passes the DOA gate and the VAD
static float fake_doa(float t, uint32_t *valid)
{
    static uint32_t n;
    float az2;
    float az = talker_az(t, &az2);
    float dt = (float)DOA_MS * 0.001f;
    for (uint32_t i = 0; i < sizeof clicks / sizeof clicks[0]; i++) {
        if (t >= clicks[i][0] && t < clicks[i][0] + dt) {
            *valid = 1U;
            return clicks[i][1];
        }
    }
    *valid = (az >= 0.0f);
    if (!*valid) {
        return 0.0f;
    }
    n++;
    if (az2 >= 0.0f && (n & 1U)) {
        az = az2;                           // two talkers: the SRP peak flips between them
    }
    if (uniform() * 100.0f < (float)STRAY_PCT) {
        return 360.0f * uniform();          // stray
    }
    return az + JITTER_DEG * (2.0f * uniform() - 1.0f);
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        g_talker_need_two = 0U;             // "every": follow every estimate, as before talker.c
    }
    (void)argv;

    // Where each LED sits (same formula as led_ring_init), so the preview draws them in the right places
    printf("led_az");
    for (uint32_t k = 0; k < TLC59116_NUM_LEDS; k++) {
#if BOARD_FLIPPED
        float a = 258.75f - 22.5f * (float)k;
#else
        float a = 281.25f + 22.5f * (float)k;
#endif
        printf(",%.2f", (double)fmodf(a + 720.0f, 360.0f));
    }
    printf("\nt_ms,talker_az");
    for (uint32_t k = 0; k < TLC59116_NUM_LEDS; k++) {
        printf(",led%u", (unsigned)k);
    }
    printf("\n");

    led_ring_init();
    float next_doa_ms = DOA_MS;
    for (uint32_t t = 0; t <= END_MS; t++) {
        stub_tick_ms = t;
        float az2;
        float az = talker_az((float)t * 0.001f, &az2);
        if ((float)t >= next_doa_ms) {
            next_doa_ms += DOA_MS;
            uint32_t valid;
            float est = fake_doa((float)t * 0.001f, &valid);
            led_ring_update(est, talker_update(est, valid, valid, t));
        }
        led_ring_task();
        if (t % 20U == 0U) {
            printf("%u,%.1f", (unsigned)t, (double)az);
            for (uint32_t k = 0; k < TLC59116_NUM_LEDS; k++) {
                printf(",%u", (unsigned)leds[k]);
            }
            printf("\n");
        }
    }
    return 0;
}
