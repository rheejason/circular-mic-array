/*
 * array_config.h: 8-mic board geometry, capture and DSP constants
 */
#ifndef ARRAY_CONFIG_H
#define ARRAY_CONFIG_H

/* Geometry: mic m at 45*m deg counter-clockwise from +x (mic 0 at +x), seen from where the sound comes from */
#define NUM_MICS            8U
#define MIC_RADIUS_M        0.055f

/* Which way up the board sits in the enclosure.
 * 0 = component side up (as the bring-up test assumed): mic 0 = MK3, MK1 at 90 deg.
 * 1 = mounted upside down (sound holes face up), mirrored left-to-right so MK1 stays at 90 deg: mic 0 = MK7.
 * Confirm with a tap test (stream_rx.py tap): tapping mic m must spike channel m.
 */
#define BOARD_FLIPPED       0

/* Audio: ADAU7118 TDM-8, 32-bit slots, 24-bit samples in the top bits, 48 kHz */
#define FS_HZ               48000U
#define BLOCK_SAMPLES       48U     // samples per mic per block (1 ms)
#define TDM_SLOTS           8U
#define CAPTURE_GAIN_BITS   2U      // +12 dB before cutting 24-bit samples to 16 bits (each +1 = +6 dB)

/* DOA (GCC-PHAT / SRP-PHAT) */
#define FRAME_LEN           512U                                // samples per mic per DOA frame (10.7 ms)
#define N_FFT               (2U * FRAME_LEN)                    // zero-padded so correlation doesn't wrap
#define DOA_K               9U                                  // frames summed per update (~10 updates/s)
#define DOA_K_LO            7U                                  // ceil(300 * N_FFT / FS_HZ)
#define DOA_K_HI            85U                                 // floor(4000 * N_FFT / FS_HZ)
#define DOA_NB              (DOA_K_HI - DOA_K_LO + 1U)          // 79 bins in band
#define NUM_PAIRS           (NUM_MICS * (NUM_MICS - 1U) / 2U)   // 28
#define SPEED_OF_SOUND      343.0f
#define DOA_MAX_SHIFT       17U                                 // largest delay 2R/c*fs = 15.4 samples, +2 for neighbours
#define DOA_GATE_DB         10.0f
#define DOA_FLOOR_RISE_DB   0.05f
#define DOA_WIN             (2U * DOA_MAX_SHIFT + 1U)           // 35 lags kept per pair (-17..+17)
#define SRP_N_ANGLES        180U                                // angles SRP tries, one every 2 deg

#endif /* ARRAY_CONFIG_H */
