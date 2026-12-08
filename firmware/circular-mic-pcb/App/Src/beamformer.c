/*
 * beamformer.c: the speech chain, one STFT hop at a time (the board pipeline of notes §5.7)
 *
 *   x_m[n] -> STFT -> Y(k,l) -> VAD -> Z = w^H y (blend MVDR) -> S = G Z (Wiener) -> ISTFT -> beam, out
 *
 * Each step is a port of the simulation (study/sim/lib):
 *   STFT / ISTFT    stft_mc.m / istft_mc.m: 512-sample sqrt-Hann frames, hop 256, overlap-add (Allen 1977)
 *   VAD             vad_energy.m  -> vad.c
 *   beam            beamform.m 'blend', mvdr_w.m -> mvdr.c
 *   post-filter     wiener_gain.m -> wiener.c
 * Two outputs go to the PC so a recording can be compared stage by stage: the beam alone (Z) and the
 * beam + Wiener output (S). Mic 0 is the unprocessed reference, as mic 1 was in the simulation.
 *
 * Framing is the rig's (nucleo-proto beamformer.c): the audio interrupt fills one hop buffer while the main
 * loop processes the other. Hop l holds input samples [l*256, (l+1)*256); the frame it completes is
 * [(l-1)*256, (l+1)*256), and after overlap-add the output for input [(l-1)*256, l*256) is final.
 *
 * Fixed latency: the output FIFO is indexed by absolute sample number. Output sample j that beam_pop sends
 * is the chain's output for input sample j - OUT_DELAY (1024 samples), always, so the PC can line the
 * processed channels up with the raw mics by shifting them back. If the main loop ever falls behind,
 * stale samples go out once (counted in g_beam_late) and the next hops land in the right place again.
 */
#include <string.h>
#include "beamformer.h"
#include "main.h"
#include "arm_math.h"
#include "vad.h"
#include "mvdr.h"
#include "wiener.h"

#define OUT_LEN     2048U       // output FIFO (power of 2, so absolute sample numbers wrap cleanly)

/* Debug values */
volatile float    g_beam_az;
volatile uint32_t g_beam_cycles;
volatile uint32_t g_beam_overruns;
volatile uint32_t g_beam_late;

/* Input framing: interrupt fills one hop buffer, main loop uses the other */
static float hops[2][NUM_MICS][BF_HOP];
static uint32_t fill_buf, fill_n, hop_count;
static volatile int32_t ready_buf = -1;
static volatile uint32_t ready_hop;                 // hop number l of the ready buffer

/* STFT */
static arm_rfft_fast_instance_f32 fft;
static float win[BF_FFT];                           // sqrt-Hann; win^2 at 50% overlap sums to 1
static float prev[NUM_MICS][BF_HOP];                // last hop of each mic = first half of the next frame
static float fft_in[BF_FFT];
static float spec[BF_FFT];                          // CMSIS packing: [X(0), X(256), Re X(1), Im X(1), ...]
static float complex Y[BF_BINS][NUM_MICS];          // y(k): the 8 mics at bin k, this frame
static float complex Z[BF_BINS];                    // beam output
static float complex S[BF_BINS];                    // beam + Wiener output
static float tail_beam[BF_HOP], tail_out[BF_HOP];   // second half of the last frame, added to the next

/* Output FIFO: main loop writes 256 per hop, interrupt reads 48 per ms */
static int16_t fifo[OUT_LEN][2];                    // [beam, out] at absolute output sample j % OUT_LEN
static volatile uint32_t out_ready;                 // samples below this absolute number are final
static uint32_t out_rd;                             // next absolute sample the interrupt sends


/* Framing (audio interrupt) */

void beam_push(const int16_t *block)
{
    for (uint32_t n = 0; n < BLOCK_SAMPLES; n++) {
        for (uint32_t m = 0; m < NUM_MICS; m++) {
            hops[fill_buf][m][fill_n] = block[n * NUM_MICS + m] / 32768.0f;   // block is m0 m1 ... m7 m0 ...
        }
        fill_n++;
        if (fill_n == BF_HOP) {
            if (ready_buf >= 0) {
                g_beam_overruns++;                  // main loop never took the last hop
            }
            ready_hop = hop_count++;
            __DMB();                                // hop and its number written before the main loop can see them
            ready_buf = (int32_t)fill_buf;
            fill_buf ^= 1U;
            fill_n = 0;
        }
    }
}

void beam_pop(int16_t *dst)
{
    if ((int32_t)(out_ready - (out_rd + BLOCK_SAMPLES)) < 0) {
        g_beam_late++;                              // main loop is behind: these samples are stale
    }
    for (uint32_t n = 0; n < BLOCK_SAMPLES; n++) {
        uint32_t j = (out_rd + n) % OUT_LEN;
        dst[2U * n]      = fifo[j][0];
        dst[2U * n + 1U] = fifo[j][1];
    }
    out_rd += BLOCK_SAMPLES;
}


/* STFT */

// This hop's 256 new samples -> Y(k) for every mic (stft_mc.m, one frame)
static void analyze(float hop[NUM_MICS][BF_HOP])
{
    for (uint32_t m = 0; m < NUM_MICS; m++) {
        for (uint32_t n = 0; n < BF_HOP; n++) {
            fft_in[n]          = prev[m][n] * win[n];
            fft_in[BF_HOP + n] = hop[m][n] * win[BF_HOP + n];
        }
        memcpy(prev[m], hop[m], sizeof prev[m]);

        arm_rfft_fast_f32(&fft, fft_in, spec, 0);
        Y[0][m] = spec[0];                          // DC and Nyquist are real and share slot 0
        Y[BF_BINS - 1U][m] = spec[1];
        for (uint32_t k = 1; k < BF_BINS - 1U; k++) {
            Y[k][m] = spec[2U * k] + I * spec[2U * k + 1U];
        }
    }
}

// One spectrum -> 256 final output samples (istft_mc.m, one frame), written to the FIFO column `col`
static void synthesize(const float complex *X, float *tail, uint32_t fifo_pos, uint32_t col)
{
    spec[0] = crealf(X[0]);                         // the imaginary parts of DC and Nyquist are dropped, like ifft(..., 'symmetric')
    spec[1] = crealf(X[BF_BINS - 1U]);
    for (uint32_t k = 1; k < BF_BINS - 1U; k++) {
        spec[2U * k]      = crealf(X[k]);
        spec[2U * k + 1U] = cimagf(X[k]);
    }
    arm_rfft_fast_f32(&fft, spec, fft_in, 1);       // inverse, includes the 1/512

    for (uint32_t n = 0; n < BF_HOP; n++) {
        float y = (tail[n] + fft_in[n] * win[n]) * 32768.0f;
        tail[n] = fft_in[BF_HOP + n] * win[BF_HOP + n];
        y = (y > 32767.0f) ? 32767.0f : (y < -32768.0f) ? -32768.0f : y;
        fifo[(fifo_pos + n) % OUT_LEN][col] = (int16_t)(y + (y >= 0.0f ? 0.5f : -0.5f));   // round: a plain
                                                    // cast chops toward 0 and turns quiet noise into dead silence
    }
}


/* Setup */

int beam_init(void)
{
    if (arm_rfft_fast_init_f32(&fft, BF_FFT) != ARM_MATH_SUCCESS) {
        return -1;
    }
    for (uint32_t n = 0; n < BF_FFT; n++) {         // periodic sqrt-Hann = half a sine
        win[n] = sinf(PI * (float)n / (float)BF_FFT);
    }
    vad_init();
    mvdr_init();
    wiener_init();
    out_ready = OUT_DELAY - BF_HOP;                 // the first 768 FIFO samples are the silence before hop 0's output
    return 0;
}


/* Main loop */

void beam_task(void)
{
    int32_t b = ready_buf;
    if (b < 0) {
        return;                                     // no hop waiting
    }
    __DMB();                                        // read the hop only after seeing ready_buf
    uint32_t l = ready_hop;
    uint32_t start = DWT->CYCCNT;

    // 1. Spectra of the newest frame
    analyze(hops[b]);
    ready_buf = -1;                                 // hop copied out, buffer free for the interrupt

    // 2. VAD; in noise-only frames the beam learns the noise
    uint32_t speech = vad_update(Y);
    if (!speech) {
        mvdr_noise_update(Y);
    }

    // 3. Re-solve a quarter of the bins (each bin every 4th frame), toward the current look direction
    mvdr_steer(g_beam_az);
    for (uint32_t k = l % MVDR_SOLVE_EVERY; k < BF_BINS; k += MVDR_SOLVE_EVERY) {
        mvdr_solve(k);
    }

    // 4. Beam, then post-filter
    mvdr_apply(Y, Z);
    wiener_apply(Z, speech, S);

    // 5. Back to time: output for input [(l-1)*256, l*256) goes to FIFO samples OUT_DELAY later
    uint32_t pos = (l - 1U) * BF_HOP + OUT_DELAY;
    synthesize(Z, tail_beam, pos, 0);
    synthesize(S, tail_out, pos, 1);
    __DMB();                                        // samples written before the interrupt can see them
    out_ready = pos + BF_HOP;

    g_beam_cycles = DWT->CYCCNT - start;
}
