/*
 * arm_math.h stand-in for building the speech chain and doa.c on a PC: the real FFT, with CMSIS-DSP's packing
 * and scaling (forward: [X(0), X(N/2), Re X(1), Im X(1), ...]; inverse includes 1/N), and the few vector helpers
 * doa.c uses.
 * A plain radix-2 FFT, written for clarity, not speed.
 */
#ifndef ARM_MATH_STUB_H
#define ARM_MATH_STUB_H

#include <stdint.h>
#include <math.h>

#define PI 3.14159265358979f

typedef enum { ARM_MATH_SUCCESS = 0, ARM_MATH_ARGUMENT_ERROR = -1 } arm_status;
typedef struct { uint16_t fftLenRFFT; } arm_rfft_fast_instance_f32;

static inline arm_status arm_rfft_fast_init_f32(arm_rfft_fast_instance_f32 *s, uint16_t n)
{
    s->fftLenRFFT = n;
    return (n >= 32 && n <= 4096 && (n & (n - 1)) == 0) ? ARM_MATH_SUCCESS : ARM_MATH_ARGUMENT_ERROR;
}

// In-place complex FFT of length n (re/im arrays), sign -1 forward, +1 inverse (unscaled)
static inline void stub_fft(double *re, double *im, uint32_t n, int sign)
{
    for (uint32_t i = 1, j = 0; i < n; i++) {           // bit-reversal permutation
        uint32_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            double t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (uint32_t len = 2; len <= n; len <<= 1) {       // butterflies
        double ang = sign * 2.0 * 3.14159265358979323846 / len;
        for (uint32_t i = 0; i < n; i += len) {
            for (uint32_t k = 0; k < len / 2; k++) {
                double wr = cos(ang * k), wi = sin(ang * k);
                double ur = re[i + k], ui = im[i + k];
                double vr = re[i + k + len / 2] * wr - im[i + k + len / 2] * wi;
                double vi = re[i + k + len / 2] * wi + im[i + k + len / 2] * wr;
                re[i + k] = ur + vr; im[i + k] = ui + vi;
                re[i + k + len / 2] = ur - vr; im[i + k + len / 2] = ui - vi;
            }
        }
    }
}

static inline void arm_rfft_fast_f32(const arm_rfft_fast_instance_f32 *s, float *p, float *out, uint8_t inverse)
{
    uint32_t n = s->fftLenRFFT;
    double re[4096], im[4096];
    if (!inverse) {
        for (uint32_t i = 0; i < n; i++) {
            re[i] = (double)p[i];
            im[i] = 0.0;
        }
        stub_fft(re, im, n, -1);
        out[0] = (float)re[0];
        out[1] = (float)re[n / 2];
        for (uint32_t k = 1; k < n / 2; k++) {
            out[2 * k] = (float)re[k];
            out[2 * k + 1] = (float)im[k];
        }
    } else {
        re[0] = (double)p[0];      im[0] = 0.0;
        re[n / 2] = (double)p[1];  im[n / 2] = 0.0;
        for (uint32_t k = 1; k < n / 2; k++) {
            re[k] = (double)p[2 * k];      im[k] = (double)p[2 * k + 1];
            re[n - k] = re[k];             im[n - k] = -im[k];      // conjugate-symmetric upper half
        }
        stub_fft(re, im, n, +1);
        for (uint32_t i = 0; i < n; i++) {
            out[i] = (float)(re[i] / n);
        }
    }
}

// Vector helpers doa.c uses, same arguments as CMSIS-DSP (complex arrays are [re, im, re, im, ...])
static inline void arm_cmplx_mag_f32(const float *src, float *dst, uint32_t n)
{
    for (uint32_t k = 0; k < n; k++) {
        dst[k] = sqrtf(src[2 * k] * src[2 * k] + src[2 * k + 1] * src[2 * k + 1]);
    }
}

static inline void arm_power_f32(const float *src, uint32_t n, float *result)
{
    float s = 0.0f;
    for (uint32_t k = 0; k < n; k++) {
        s += src[k] * src[k];
    }
    *result = s;
}

static inline void arm_cmplx_mult_real_f32(const float *cmplx, const float *real, float *dst, uint32_t n)
{
    for (uint32_t k = 0; k < n; k++) {
        dst[2 * k] = cmplx[2 * k] * real[k];
        dst[2 * k + 1] = cmplx[2 * k + 1] * real[k];
    }
}

static inline void arm_max_f32(const float *src, uint32_t n, float *max, uint32_t *idx)
{
    uint32_t best = 0;
    for (uint32_t k = 1; k < n; k++) {
        if (src[k] > src[best]) {
            best = k;
        }
    }
    *max = src[best];
    *idx = best;
}

#endif /* ARM_MATH_STUB_H */
