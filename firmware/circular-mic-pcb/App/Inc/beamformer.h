/*
 * beamformer.h: the speech chain, STFT -> VAD -> blend MVDR -> Wiener -> ISTFT (same API as nucleo-proto's DAS)
 */
#ifndef BEAMFORMER_H
#define BEAMFORMER_H

#include <stdint.h>
#include "array_config.h"

int  beam_init(void);
void beam_push(const int16_t *block);   // add 1 ms of the 8 mics (called from the audio interrupt)
void beam_pop(int16_t *dst);            // take 1 ms of output: beam, out, beam, out ... (audio interrupt)
void beam_task(void);                   // process a hop when one is ready (main loop)

/* Steering and debug values (Live Expressions) */
extern volatile float    g_beam_az;         // look direction (deg, CCW from mic 0); app_main sets it from the DOA
extern volatile uint32_t g_beam_cycles;     // CPU cycles of the last hop (one hop = 5.33 ms = 2.13M cycles at 400 MHz)
extern volatile uint32_t g_beam_overruns;   // hops the main loop missed (expect 0)
extern volatile uint32_t g_beam_late;       // 1 ms blocks sent before their output was ready (expect 0)

#endif /* BEAMFORMER_H */
