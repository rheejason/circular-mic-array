/*
 * mvdr.c: blend MVDR beam weights per STFT bin (port of study/sim/lib/beamform.m 'blend', mvdr_w.m,
 * steer_vec.m and diffuse_coh.m)
 *
 * Every beam in the study is one formula with a different noise model Phi (notes §3.1, Capon 1969):
 *   w = Phi^-1 d / (d^H Phi^-1 d)            keeps the talker (w^H d = 1), lets through the least noise
 * The board's Phi is the blend (notes §3.6, decided §5.7):
 *   Phi = (1 - beta) Phi_n + beta s2 Gamma + eps s2 I,    s2 = tr(Phi_n) / M,  beta = 0.5, eps = 0.01
 *   Phi_n(l) = alpha Phi_n(l-1) + (1 - alpha) y y^H      in frames the VAD calls noise (alpha = 0.98)
 *   Gamma_mn = sin(2 pi f d_mn / c) / (2 pi f d_mn / c)   diffuse noise coherence (Bitzer & Simmer 2001)
 *   d_m = exp(+j 2 pi f tau_m), tau_m = (u . p_m) / c     steering, the same convention as steer_vec.m
 * Until 16 noise frames have been seen, Phi = Gamma + eps I: the superdirective beam (the fallback, B in §5.7).
 * eps s2 I is diagonal loading (Cox, Zeskind & Owen 1987); it keeps the beam from amplifying mic self-noise.
 *
 * The solve never forms Phi^-1 (like mvdr_w.m): factor Phi = L L^H (Cholesky), then the two triangular solves
 * L z = d and L^H x = z give x = Phi^-1 d, and w = x / (d^H x).
 * Each bin is re-solved every MVDR_SOLVE_EVERY frames (beamformer.c), which also picks up a new look direction.
 * Indices: bin k = 0..256 (f = k * 93.75 Hz), mics m, i, j = 0..7 (mic 0 at +x, counter-clockwise).
 */
#include <math.h>
#include "mvdr.h"

#define M       NUM_MICS
#define PI_F    3.14159265f

/* Debug values */
volatile uint32_t g_mvdr_noise_frames;
volatile uint32_t g_mvdr_solve_fails;

static float complex phi_n[BF_BINS][M][M];  // Phi_n(k); only the lower triangle (i >= j) is kept, the rest is its conjugate
static float complex w[BF_BINS][M];         // weights w(k); the beam output is Z = w^H y
static float gamma_s[BF_BINS][M / 2U + 1U]; // Gamma depends only on how many places apart two mics are round the ring (0..4)
static float px[M], py[M];                  // mic positions (m)
static float tau[M];                        // tau_m for the current look direction (s)


/* Private functions */

static float diffuse_coh(uint32_t k, uint32_t i, uint32_t j)   // Gamma_ij at bin k
{
    uint32_t s = (i > j) ? i - j : j - i;
    if (s > M / 2U) {
        s = M - s;
    }
    return gamma_s[k][s];
}

static void steer_vec(uint32_t k, float complex d[M])
{
    float f = (float)k * (float)FS_HZ / (float)BF_FFT;
    for (uint32_t m = 0; m < M; m++) {
        float ph = 2.0f * PI_F * f * tau[m];
        d[m] = cosf(ph) + I * sinf(ph);
    }
}

// Lower Cholesky factor of a Hermitian positive definite A, in place: A = L L^H (Golub & Van Loan, Alg. 4.2.1).
// Reads and writes only the lower triangle. Returns -1 if A is not positive definite.
static int cholesky(float complex A[M][M])
{
    for (uint32_t j = 0; j < M; j++) {
        float s = crealf(A[j][j]);
        for (uint32_t p = 0; p < j; p++) {
            s -= crealf(A[j][p] * conjf(A[j][p]));
        }
        if (s <= 0.0f) {
            return -1;
        }
        float ljj = sqrtf(s);
        A[j][j] = ljj;
        for (uint32_t i = j + 1U; i < M; i++) {
            float complex t = A[i][j];
            for (uint32_t p = 0; p < j; p++) {
                t -= A[i][p] * conjf(A[j][p]);
            }
            A[i][j] = t / ljj;
        }
    }
    return 0;
}

// x = A^-1 d with A = L L^H: forward solve L z = d, then backward solve L^H x = z
static void solve(float complex L[M][M], const float complex d[M], float complex x[M])
{
    float complex z[M];
    for (uint32_t i = 0; i < M; i++) {
        float complex t = d[i];
        for (uint32_t p = 0; p < i; p++) {
            t -= L[i][p] * z[p];
        }
        z[i] = t / crealf(L[i][i]);
    }
    for (int32_t i = M - 1; i >= 0; i--) {
        float complex t = z[i];
        for (uint32_t p = (uint32_t)i + 1U; p < M; p++) {
            t -= conjf(L[p][i]) * x[p];
        }
        x[i] = t / crealf(L[i][i]);
    }
}


/* Public functions */

void mvdr_init(void)
{
    for (uint32_t m = 0; m < M; m++) {              // mic 0 at +x, counter-clockwise (same as doa.c)
        float angle = 2.0f * PI_F * (float)m / (float)M;
        px[m] = MIC_RADIUS_M * cosf(angle);
        py[m] = MIC_RADIUS_M * sinf(angle);
    }

    for (uint32_t s = 0; s <= M / 2U; s++) {        // distance between mic 0 and mic s
        float dist = hypotf(px[s] - px[0], py[s] - py[0]);
        for (uint32_t k = 0; k < BF_BINS; k++) {
            float x = 2.0f * PI_F * ((float)k * (float)FS_HZ / (float)BF_FFT) * dist / SPEED_OF_SOUND;
            gamma_s[k][s] = (x == 0.0f) ? 1.0f : sinf(x) / x;
        }
    }

    for (uint32_t k = 0; k < BF_BINS; k++) {
        for (uint32_t i = 0; i < M; i++) {
            for (uint32_t j = 0; j < M; j++) {
                phi_n[k][i][j] = 0.0f;
            }
        }
    }
    g_mvdr_noise_frames = 0;

    mvdr_steer(0.0f);
    for (uint32_t k = 0; k < BF_BINS; k++) {
        mvdr_solve(k);
    }
}

void mvdr_noise_update(float complex Y[BF_BINS][NUM_MICS])
{
    for (uint32_t k = 0; k < BF_BINS; k++) {
        const float complex *y = Y[k];
        for (uint32_t i = 0; i < M; i++) {
            for (uint32_t j = 0; j <= i; j++) {
                phi_n[k][i][j] = MVDR_ALPHA * phi_n[k][i][j] + (1.0f - MVDR_ALPHA) * y[i] * conjf(y[j]);
            }
        }
    }
    g_mvdr_noise_frames++;
}

void mvdr_steer(float az_deg)
{
    float az = az_deg * (PI_F / 180.0f);
    float ux = cosf(az), uy = sinf(az);             // unit vector toward the talker, in the array plane
    for (uint32_t m = 0; m < M; m++) {
        tau[m] = (ux * px[m] + uy * py[m]) / SPEED_OF_SOUND;   // how much earlier mic m hears the talker than the centre
    }
}

void mvdr_solve(uint32_t k)
{
    float complex A[M][M];                          // the noise model Phi (lower triangle)
    float complex d[M], x[M];

    if (g_mvdr_noise_frames < MVDR_MIN_FRAMES) {
        // Superdirective: Gamma + eps I
        for (uint32_t i = 0; i < M; i++) {
            for (uint32_t j = 0; j <= i; j++) {
                A[i][j] = diffuse_coh(k, i, j) + ((i == j) ? MVDR_EPS : 0.0f);
            }
        }
    } else {
        // Blend: (1 - beta) Phi_n + beta s2 Gamma + eps s2 I
        float s2 = 0.0f;
        for (uint32_t i = 0; i < M; i++) {
            s2 += crealf(phi_n[k][i][i]);
        }
        s2 /= (float)M;
        for (uint32_t i = 0; i < M; i++) {
            for (uint32_t j = 0; j <= i; j++) {
                A[i][j] = (1.0f - MVDR_BETA) * phi_n[k][i][j] + MVDR_BETA * s2 * diffuse_coh(k, i, j)
                        + ((i == j) ? MVDR_EPS * s2 : 0.0f);
            }
        }
    }

    if (cholesky(A) != 0) {
        g_mvdr_solve_fails++;                       // keep this bin's previous weights
        return;
    }
    steer_vec(k, d);
    solve(A, d, x);                                 // x = Phi^-1 d

    float complex dhx = 0.0f;                       // d^H Phi^-1 d (real and > 0)
    for (uint32_t m = 0; m < M; m++) {
        dhx += conjf(d[m]) * x[m];
    }
    float scale = 1.0f / crealf(dhx);
    for (uint32_t m = 0; m < M; m++) {
        w[k][m] = x[m] * scale;
    }
}

void mvdr_apply(float complex Y[BF_BINS][NUM_MICS], float complex Z[BF_BINS])
{
    for (uint32_t k = 0; k < BF_BINS; k++) {
        float complex z = 0.0f;
        for (uint32_t m = 0; m < M; m++) {
            z += conjf(w[k][m]) * Y[k][m];
        }
        Z[k] = z;
    }
}
