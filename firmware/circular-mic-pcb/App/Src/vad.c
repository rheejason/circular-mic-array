/*
 * vad.c: energy voice activity detector, one decision per STFT frame (port of study/sim/lib/vad_energy.m)
 *
 * "Speech" = the frame's energy is well above the quietest recent frame (notes §3.5, option 1):
 *   E(l)     = mean over mics m and bins k in 300-4000 Hz of |Y_m(k,l)|^2
 *   Es(l)    = 0.7 Es(l-1) + 0.3 E(l)                   light smoothing
 *   floor(l) = min of Es over the last 1.5 s            what the room sounds like with nobody talking
 *   raw(l)   = Es(l) > floor(l) * 10^(6/10)             6 dB above the floor
 *   speech(l) = raw in any of the last 20 frames         hold 100 ms so word endings count as speech
 *
 * The beam (noise covariance) and the Wiener filter (noise PSD) only learn the noise in frames this calls
 * noise. Known failures (notes §3.5, §5.2): steady noise as loud as speech, and long talk spurts that lift
 * the floor. The cheaper upgrades are listed in notes §6.5.
 */
#include <math.h>
#include "vad.h"

#define SMOOTH      0.7f                                // filter(0.3, [1 -0.7], E) in vad_energy.m
#define HIST_LEN    (VAD_WIN_FRAMES + 1U)               // movmin(Es, [281 0]): this frame and 281 before it

/* Debug values */
volatile float    g_vad_level_db;
volatile float    g_vad_floor_db;
volatile uint32_t g_vad_speech;

static float    hist[HIST_LEN];         // Es of the last HIST_LEN frames (ring)
static uint32_t hist_pos, hist_count;
static float    es;                     // Es(l-1)
static uint32_t since_raw;              // frames since raw was last true


void vad_init(void)
{
    hist_pos = 0;
    hist_count = 0;
    since_raw = VAD_HANG_FRAMES + 1U;   // start as "no speech"
}

uint32_t vad_update(float complex Y[BF_BINS][NUM_MICS])
{
    // 1. Band energy, mean over bins and mics
    float e = 0.0f;
    for (uint32_t k = VAD_K_LO; k <= VAD_K_HI; k++) {
        for (uint32_t m = 0; m < NUM_MICS; m++) {
            float re = crealf(Y[k][m]), im = cimagf(Y[k][m]);
            e += re * re + im * im;
        }
    }
    e /= (float)((VAD_K_HI - VAD_K_LO + 1U) * NUM_MICS);

    // 2. Smooth (the first frame starts the smoother at its own value)
    es = (hist_count == 0U) ? e : SMOOTH * es + (1.0f - SMOOTH) * e;

    // 3. Floor = minimum over the last 1.5 s, this frame included
    hist[hist_pos] = es;
    hist_pos = (hist_pos + 1U) % HIST_LEN;
    if (hist_count < HIST_LEN) {
        hist_count++;
    }
    float floor_e = hist[0];
    for (uint32_t i = 1; i < hist_count; i++) {
        floor_e = fminf(floor_e, hist[i]);
    }

    // 4. Threshold, then hold for VAD_HANG_FRAMES
    const float thr = powf(10.0f, VAD_THR_DB / 10.0f);
    uint32_t raw = es > floor_e * thr;
    since_raw = raw ? 0U : (since_raw > VAD_HANG_FRAMES ? since_raw : since_raw + 1U);
    uint32_t speech = since_raw <= VAD_HANG_FRAMES;

    g_vad_level_db = 10.0f * log10f(es + 1e-20f);
    g_vad_floor_db = 10.0f * log10f(floor_e + 1e-20f);
    g_vad_speech = speech;
    return speech;
}
