/*
 * array_config.h: 8-mic board geometry, capture and DSP constants
 */
#ifndef ARRAY_CONFIG_H
#define ARRAY_CONFIG_H

/* Geometry: mic m at 45*m deg counter-clockwise from +x (mic 0 at +x), seen from where the sound comes from */
#define NUM_MICS            8U
#define MIC_RADIUS_M        0.055f

/* Which way up the board sits. The mics are bottom-port: sound enters through the side without components.
 * 1 = sound holes up, components down (how it sits in use): mic 0 = MK7, MK1 at 90 deg.
 * 0 = component side up (the first bench bring-up): mic 0 = MK3, MK1 at 90 deg.
 * Either way the beam and the LEDs point at the talker (mics and LEDs are on the same board, so both mirror);
 * the setting makes angles and mic numbers read counter-clockwise as seen from above.
 */
#define BOARD_FLIPPED       1

/* Audio: ADAU7118 TDM-8, 32-bit slots, 24-bit samples in the top bits, 48 kHz */
#define FS_HZ               48000U
#define BLOCK_SAMPLES       48U     // samples per mic per block (1 ms)
#define TDM_SLOTS           8U
#define CAPTURE_GAIN_BITS   4U      // +24 dB before cutting 24-bit samples to 16 bits (each +1 = +6 dB).
                                    // At 2 (+12 dB) speech peaked near -33 dBFS and the processed output in
                                    // pauses sat below one 16-bit step. At 4 a hard tap or clang right at a
                                    // mic can clip (g_clip_count); speech should not.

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

/* Speech chain: STFT -> blend MVDR beam -> Wiener post-filter -> ISTFT (beamformer.c).
 * The values are the simulation's (study/sim/lib/sim_config.m), chosen in notes §5.7 on 2026-12-06. */
#define BF_FFT              512U                                // STFT frame = FFT size (10.7 ms), sqrt-Hann
#define BF_HOP              (BF_FFT / 2U)                       // a new frame every 256 samples (5.33 ms)
#define BF_BINS             (BF_FFT / 2U + 1U)                  // 257 bins, k = 0 (DC) .. 256 (24 kHz)
#define OUT_DELAY           (4U * BF_HOP)                       // processed audio lags the mics by 1024 samples (21.3 ms)

#define MVDR_EPS            0.01f       // cfg.eps        diagonal loading epsilon
#define MVDR_ALPHA          0.98f       // cfg.alpha      noise covariance memory (tau = 267 ms)
#define MVDR_BETA           0.5f        // cfg.beta       blend weight on the diffuse model (1 = superdirective)
#define MVDR_MIN_FRAMES     16U         // cfg.min_frames noise frames before leaving superdirective (2M)
#define MVDR_SOLVE_EVERY    4U          // each bin's weights are re-solved every 4th frame (notes §5.6)

#define WIENER_MU           0.5f        // cfg.mu         noise reduction vs talker distortion
#define WIENER_GMIN_DB      (-15.0f)    // cfg.g_min_db   gain floor
#define WIENER_DD_A         0.98f       // cfg.dd_a       decision-directed smoothing
#define WIENER_ALPHA_N      0.95f       // cfg.alpha_n    noise PSD memory
#define WIENER_INIT_FRAMES  20U         // noise PSD starts as the mean of the first 20 frames

#define VAD_K_LO            4U          // cfg.vad_band   300-4000 Hz -> bins 4..42 (93.75 Hz per bin)
#define VAD_K_HI            42U
#define VAD_THR_DB          6.0f        // cfg.vad_thr_db speech if this far above the noise floor
#define VAD_WIN_FRAMES      281U        // cfg.vad_win_s  floor = minimum over the last 1.5 s of frames
#define VAD_HANG_FRAMES     19U         // cfg.vad_hang_ms hold 100 ms after the last detection

/* USB stream (stream.c): raw mics first, then the beam and the output */
#define STREAM_MICS         8U          // raw mics sent to the PC; set to 1 (mic 0 only) if the PC reports gaps
#define STREAM_CH           (STREAM_MICS + 2U)

#endif /* ARRAY_CONFIG_H */
