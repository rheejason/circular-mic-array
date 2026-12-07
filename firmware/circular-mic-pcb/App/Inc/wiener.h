/*
 * wiener.h: single-channel Wiener post-filter on the beam output (port of study/sim/lib/wiener_gain.m)
 */
#ifndef WIENER_H
#define WIENER_H

#include <stdint.h>
#include <complex.h>
#include "array_config.h"

void wiener_init(void);
void wiener_apply(const float complex Z[BF_BINS], uint32_t speech, float complex S[BF_BINS]);  // S = G Z

/* Debug values (Live Expressions) */
extern volatile float g_wiener_gain_db;     // mean gain over 300-4000 Hz in the last frame (0 dB = untouched)

#endif /* WIENER_H */
