/*
 * mic_capture.h: SAI1 TDM-8 capture from the ADAU7118, 1 ms blocks of int16 audio in mic order
 */
#ifndef MIC_CAPTURE_H
#define MIC_CAPTURE_H

#include <stdint.h>

int mic_capture_start(void);    // start capture, returns 0 on success

/* Debug values (Live Expressions) */
extern volatile uint32_t g_cb_count;        // blocks processed, goes up 1000 per second
extern volatile uint32_t g_proc_cycles;     // CPU cycles for the last block (400000 = 1 ms at 400 MHz)
extern volatile uint32_t g_sai_err_count;   // SAI errors, should stay 0
extern volatile uint32_t g_clip_count;      // samples that hit +-32767 after the gain (raise headroom if it climbs)

#endif /* MIC_CAPTURE_H */
