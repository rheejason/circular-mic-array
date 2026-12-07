/*
 * mvdr.h: blend MVDR beam weights per STFT bin (port of study/sim/lib/beamform.m 'blend', mvdr_w.m,
 * steer_vec.m and diffuse_coh.m)
 */
#ifndef MVDR_H
#define MVDR_H

#include <stdint.h>
#include <complex.h>
#include "array_config.h"

void mvdr_init(void);                                         // diffuse coherence table, superdirective weights at 0 deg
void mvdr_noise_update(float complex Y[BF_BINS][NUM_MICS]);  // a noise-only frame: Phi_n <- a Phi_n + (1-a) y y^H
void mvdr_steer(float az_deg);                               // talker direction for the next solves (CCW from mic 0)
void mvdr_solve(uint32_t k);                                 // re-solve the weights of bin k
void mvdr_apply(float complex Y[BF_BINS][NUM_MICS], float complex Z[BF_BINS]);   // Z(k) = w(k)^H y(k)

/* Debug values (Live Expressions) */
extern volatile uint32_t g_mvdr_noise_frames;   // noise frames learned; < 16 means still superdirective
extern volatile uint32_t g_mvdr_solve_fails;    // solves skipped because the noise model wasn't positive definite (expect 0)

#endif /* MVDR_H */
