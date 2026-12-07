/*
 * wiener.c: single-channel Wiener post-filter on the beam output (port of study/sim/lib/wiener_gain.m)
 *
 * Per bin k of the beam output Z = S + N (notes §4.2-4.4):
 *   noise PSD      phi_n = a_n phi_n + (1 - a_n) |Z|^2         in frames the VAD calls noise; held in speech
 *   a posteriori   gamma = |Z|^2 / phi_n                       what we measure now (noisy)
 *   a priori       xi = a |S_hat(l-1)|^2 / phi_n + (1 - a) max(gamma - 1, 0)    decision-directed, a = 0.98
 *   gain           G = max(xi / (xi + mu), G_min)              mu = 0.5, G_min = -15 dB
 *   output         S_hat = G Z
 *
 * mu = 1 is the Wiener gain xi / (1 + xi); mu = 0.5 removes less noise and distorts the talker less, which
 * gave the best SI-SDR and STOI in the simulation (notes §5.7). The floor and the decision-directed xi keep
 * isolated noise bins from popping on and off (musical noise, §4.4).
 *
 * Start-up: the simulation set phi_n to the mean of the first 20 frames (the recording started with noise).
 * Here phi_n is the running mean of the frames seen so far for the first 20 frames, the causal version.
 */
#include <math.h>
#include "wiener.h"

#define TINY    1e-20f      // keeps silent bins from dividing by 0 (realmin in the MATLAB)

/* Debug values */
volatile float g_wiener_gain_db;

static float    phi_n[BF_BINS];     // noise PSD estimate per bin
static float    s2_prev[BF_BINS];   // |S_hat(l-1)|^2
static uint32_t frames;


void wiener_init(void)
{
    for (uint32_t k = 0; k < BF_BINS; k++) {
        phi_n[k] = 0.0f;
        s2_prev[k] = 0.0f;
    }
    frames = 0;
}

void wiener_apply(const float complex Z[BF_BINS], uint32_t speech, float complex S[BF_BINS])
{
    const float g_min = powf(10.0f, WIENER_GMIN_DB / 20.0f);
    float band_gain = 0.0f;

    for (uint32_t k = 0; k < BF_BINS; k++) {
        float re = crealf(Z[k]), im = cimagf(Z[k]);
        float p = re * re + im * im;                                // |Z|^2

        // 1. Noise PSD
        if (frames < WIENER_INIT_FRAMES) {
            phi_n[k] += (p - phi_n[k]) / (float)(frames + 1U);      // mean of the frames so far
        } else if (!speech) {
            phi_n[k] = WIENER_ALPHA_N * phi_n[k] + (1.0f - WIENER_ALPHA_N) * p;
        }

        // 2. SNRs and gain
        float pn = fmaxf(phi_n[k], TINY);
        float gamma = p / pn;
        float xi = WIENER_DD_A * s2_prev[k] / pn + (1.0f - WIENER_DD_A) * fmaxf(gamma - 1.0f, 0.0f);
        float g = fmaxf(xi / (xi + WIENER_MU), g_min);

        S[k] = g * Z[k];
        s2_prev[k] = g * g * p;
        if (k >= VAD_K_LO && k <= VAD_K_HI) {
            band_gain += g;
        }
    }
    if (frames < WIENER_INIT_FRAMES) {
        frames++;
    }
    g_wiener_gain_db = 20.0f * log10f(band_gain / (float)(VAD_K_HI - VAD_K_LO + 1U));
}
