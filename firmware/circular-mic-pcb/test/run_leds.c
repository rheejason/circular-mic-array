/*
 * run_leds.c: runs the board's LED ring code (App/Src/led_ring.c, unchanged) on a PC through a scripted
 * conversation and prints what each LED shows, every 20 ms, for led_preview.html.
 *
 *   ./run_leds > leds.csv
 *
 * The DOA is faked: an estimate every 96 ms (DOA_K frames, as doa.c) with +-6 deg of jitter while someone
 * talks, "not valid" otherwise. Edit the script below to try other conversations.
 */
#include <math.h>
#include <stdio.h>
#include "array_config.h"
#include "led_ring.h"
#include "tlc59116.h"

typedef struct { float t0, t1, az0, az1; } talk_t;     // someone talks from t0 to t1 (s), moving from az0 to az1 (deg)

static const talk_t script[] = {
    { 1.5f,  4.0f,  30.0f,  30.0f},     // A
    { 4.0f,  5.5f, 210.0f, 210.0f},     // B, straight across the table
    { 5.5f,  7.0f,  30.0f,  30.0f},     // A
    { 7.0f,  8.5f, 210.0f, 210.0f},     // B
    { 9.0f, 10.5f,  30.0f,  30.0f},     // A after a 0.5 s pause (shorter than the 1 s hold)
    {10.5f, 12.0f, 120.0f, 120.0f},     // C, a quarter turn from A
    {12.0f, 15.0f, 120.0f, 200.0f},     // C walks round the table
};
#define END_MS      17000U
#define DOA_MS      ((float)(DOA_K * FRAME_LEN) * 1000.0f / (float)FS_HZ)
#define JITTER_DEG  6.0f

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

// The talker's true angle at time t, or -1 if nobody talks
static float talker_az(float t)
{
    for (uint32_t i = 0; i < sizeof script / sizeof script[0]; i++) {
        if (t >= script[i].t0 && t < script[i].t1) {
            float x = (t - script[i].t0) / (script[i].t1 - script[i].t0);
            return script[i].az0 + x * (script[i].az1 - script[i].az0);
        }
    }
    return -1.0f;
}

static float jitter(void)                   // uniform in -JITTER_DEG..+JITTER_DEG, same every run
{
    static uint32_t s = 12345U;
    s = s * 1664525U + 1013904223U;
    return JITTER_DEG * ((float)(s >> 8) / 8388608.0f - 1.0f);
}

int main(void)
{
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
        float az = talker_az((float)t * 0.001f);
        if ((float)t >= next_doa_ms) {
            next_doa_ms += DOA_MS;
            led_ring_update(az >= 0.0f ? az + jitter() : 0.0f, az >= 0.0f);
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
