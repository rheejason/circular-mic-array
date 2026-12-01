/*
 * app_main.c: start-up and main loop for the 8-mic board
 *
 * Audio interrupt (every 1 ms): mic_capture -> stream_push (USB) and doa_push (DOA frames)
 * Main loop: stream_task sends USB packets, doa_task runs SRP-PHAT (~10 updates/s), the LED ring follows it.
 */
#include "app_main.h"
#include "main.h"
#include "mic_capture.h"
#include "stream.h"
#include "doa.h"
#include "led_ring.h"

void app_init(void)
{
    // Caches: the DSP buffers live in AXI SRAM, which is slow uncached. The only DMA buffer (dma_buf in
    // mic_capture.c) is invalidated before each read; USB FS and I2C use no DMA.
    SCB_EnableICache();
    SCB_EnableDCache();

    led_ring_init();                // LEDs are optional: a failure shows in g_led_i2c_errors, audio still runs
    if (doa_init() != 0) {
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
        led_ring_update(g_doa_az, g_doa_valid);
    }
    led_ring_task();
}
