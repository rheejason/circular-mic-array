/*
 * app_main.c: start-up and main loop for the 8-mic board
 *
 * Audio interrupt (every 1 ms): mic_capture -> beam_push / beam_pop (speech chain), stream_push (USB), doa_push
 * Main loop: stream_task sends USB packets, doa_task runs SRP-PHAT (~10 updates/s), talker decides which
 * estimates the beam and the LED ring follow, beam_task runs the speech chain (one hop every 5.33 ms).
 *
 * Nothing waits for the PC: the board starts streaming as soon as USB is configured, and the PC app records
 * whenever it wants.
 */
#include "app_main.h"
#include "main.h"
#include "mic_capture.h"
#include "stream.h"
#include "doa.h"
#include "beamformer.h"
#include "vad.h"
#include "talker.h"
#include "led_ring.h"

volatile uint32_t g_beam_follow_doa = 1;    // set to 0 in Live Expressions, then write g_beam_az to hold a fixed look direction

void app_init(void)
{
    // Caches: the DSP buffers live in AXI SRAM, which is slow uncached. The only DMA buffer (dma_buf in
    // mic_capture.c) is invalidated before each read; USB FS and I2C use no DMA.
    SCB_EnableICache();
    SCB_EnableDCache();

    led_ring_init();                // LEDs are optional: a failure shows in g_led_i2c_errors, audio still runs
    if (doa_init() != 0 || beam_init() != 0) {
        Error_Handler();
    }
    if (mic_capture_start() != 0) {
        Error_Handler();
    }
}

void app_loop(void)
{
    static uint32_t last_doa_update;

    stream_task();
    doa_task();

    if (g_doa_updates != last_doa_update) {         // a new DOA estimate is out
        last_doa_update = g_doa_updates;
        // talker.c: someone is talking (DOA gate and VAD) and it is not a stray estimate
        uint32_t follow = talker_update(g_doa_az, g_doa_valid, g_vad_speech, HAL_GetTick());
        led_ring_update(g_doa_az, follow);
        if (g_beam_follow_doa && follow) {
            g_beam_az = g_doa_az;                   // hold the last direction while nobody talks
        }
    }
    beam_task();
    led_ring_task();
}
