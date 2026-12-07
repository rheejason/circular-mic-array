/*
 * vad.h: energy voice activity detector, one decision per STFT frame (port of study/sim/lib/vad_energy.m)
 */
#ifndef VAD_H
#define VAD_H

#include <stdint.h>
#include <complex.h>
#include "array_config.h"

void     vad_init(void);
uint32_t vad_update(float complex Y[BF_BINS][NUM_MICS]);   // this frame's spectra -> 1 = speech, 0 = noise only

/* Debug values (Live Expressions) */
extern volatile float    g_vad_level_db;    // smoothed band energy of the last frame
extern volatile float    g_vad_floor_db;    // its minimum over the last 1.5 s
extern volatile uint32_t g_vad_speech;      // last decision

#endif /* VAD_H */
