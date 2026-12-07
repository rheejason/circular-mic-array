/*
 * run_chain.c: runs the board's speech chain (App/Src beamformer.c, mvdr.c, vad.c, wiener.c, unchanged) on a PC
 *
 *   run_chain mics_8ch.wav out.wav [look_az_deg]
 *
 * Input: 8-channel 16-bit 48 kHz WAV in board mic order (a recorder take's mics_8ch.wav, or a simulated scene).
 * Output: 2-channel WAV [beam, out], lined up with the input (the OUT_DELAY is taken back out).
 * The look direction is fixed (default 0 deg); on the board it follows the DOA.
 * Blocks go in exactly as the audio interrupt sends them (48 samples), and each hop is processed before the
 * next block, as if the main loop always kept up. See README.md for the build line.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "beamformer.h"

static int16_t *read_wav(const char *path, uint32_t *frames)
{
    FILE *f = fopen(path, "rb");
    uint8_t hdr[12], ck[8];
    uint16_t fmt[8] = {0};
    int16_t *pcm = NULL;

    if (f == NULL || fread(hdr, 1, 12, f) != 12 || memcmp(hdr, "RIFF", 4) || memcmp(hdr + 8, "WAVE", 4)) {
        fprintf(stderr, "%s: not a WAV file\n", path);
        exit(1);
    }
    while (fread(ck, 1, 8, f) == 8) {
        uint32_t size = ck[4] | ck[5] << 8 | ck[6] << 16 | (uint32_t)ck[7] << 24;
        if (!memcmp(ck, "fmt ", 4)) {
            fread(fmt, 1, sizeof fmt, f);           // format, channels, rate (2 words), byte rate (2), align, bits
            fseek(f, (long)size - (long)sizeof fmt, SEEK_CUR);
        } else if (!memcmp(ck, "data", 4)) {
            if (fmt[1] != NUM_MICS || fmt[2] != FS_HZ || fmt[7] != 16) {
                fprintf(stderr, "%s: need %u channels, %u Hz, 16-bit\n", path, NUM_MICS, FS_HZ);
                exit(1);
            }
            *frames = size / (2U * NUM_MICS);
            pcm = malloc(size);
            fread(pcm, 1, size, f);
            break;
        } else {
            fseek(f, (long)(size + (size & 1U)), SEEK_CUR);
        }
    }
    fclose(f);
    if (pcm == NULL) {
        fprintf(stderr, "%s: no audio data\n", path);
        exit(1);
    }
    return pcm;
}

static void write_wav(const char *path, const int16_t *pcm, uint32_t frames, uint16_t ch)
{
    uint32_t bytes = frames * ch * 2U, rate = FS_HZ, byte_rate = FS_HZ * ch * 2U, riff = 36U + bytes;
    uint16_t pcm_fmt = 1, align = (uint16_t)(ch * 2U), bits = 16;
    uint32_t fmt_size = 16;
    FILE *f = fopen(path, "wb");
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmt_size, 4, 1, f); fwrite(&pcm_fmt, 2, 1, f); fwrite(&ch, 2, 1, f);
    fwrite(&rate, 4, 1, f); fwrite(&byte_rate, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f); fwrite(pcm, 2, (size_t)frames * ch, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s mics_8ch.wav out.wav [look_az_deg]\n", argv[0]);
        return 1;
    }
    uint32_t frames;
    int16_t *in = read_wav(argv[1], &frames);
    uint32_t blocks = (frames + OUT_DELAY + BLOCK_SAMPLES - 1U) / BLOCK_SAMPLES;   // extra blocks flush the delay
    int16_t *proc = calloc((size_t)blocks * BLOCK_SAMPLES * 2U, sizeof(int16_t));
    int16_t block[BLOCK_SAMPLES * NUM_MICS];

    if (beam_init() != 0) {
        fprintf(stderr, "beam_init failed\n");
        return 1;
    }
    g_beam_az = (argc > 3) ? strtof(argv[3], NULL) : 0.0f;

    for (uint32_t b = 0; b < blocks; b++) {
        for (uint32_t n = 0; n < BLOCK_SAMPLES; n++) {
            uint32_t t = b * BLOCK_SAMPLES + n;
            for (uint32_t m = 0; m < NUM_MICS; m++) {
                block[n * NUM_MICS + m] = (t < frames) ? in[(size_t)t * NUM_MICS + m] : 0;
            }
        }
        beam_push(block);           // audio interrupt
        beam_task();                // main loop
        beam_pop(&proc[(size_t)b * BLOCK_SAMPLES * 2U]);
    }

    write_wav(argv[2], proc + (size_t)OUT_DELAY * 2U, frames, 2);
    printf("%u samples, look %.1f deg, late blocks %u, overruns %u\n",
           frames, (double)g_beam_az, g_beam_late, g_beam_overruns);
    free(in);
    free(proc);
    return 0;
}
