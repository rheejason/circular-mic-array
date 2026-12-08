/*
 * mic_capture.c: SAI1 TDM-8 capture from the ADAU7118, 1 ms blocks of int16 audio in mic order
 *
 * The DMA fills a circular buffer of two 1 ms halves. Each half: 48 frames x 8 slots of 32 bits.
 * Per half: drop the cached copy, put the slots in mic order, remove DC, apply the gain, cut to 16 bits,
 * then hand the block to the speech chain, the stream and the DOA.
 */
#include "mic_capture.h"
#include "array_config.h"
#include "main.h"
#include "stream.h"
#include "doa.h"
#include "beamformer.h"

#define HALF_WORDS      (BLOCK_SAMPLES * TDM_SLOTS)    // 384 32-bit words = 1 ms
#define BUF_WORDS       (2U * HALF_WORDS)              // DMA fills one half while we read the other
#define DC_POLE         0.9974f                        // DC blocker corner ~20 Hz: 1 - 2*pi*20/48000

extern SAI_HandleTypeDef hsai_BlockA1;

/* Debug values */
volatile uint32_t g_cb_count;
volatile uint32_t g_proc_cycles;
volatile uint32_t g_sai_err_count;
volatile uint32_t g_clip_count;

/* TDM slot of each mic. Slot k = ADAU7118 channel k; on each data line the SELECT = 1V8 mic comes first.
 * Slots carry: 0 MK2, 1 MK1, 2 MK4, 3 MK3, 4 MK6, 5 MK5, 6 MK8, 7 MK7 (checked with the bring-up test). */
#if BOARD_FLIPPED
// m:    0    1    2    3    4    5    6    7
// MK:   MK7  MK8  MK1  MK2  MK3  MK4  MK5  MK6
static const uint8_t slot_of_mic[NUM_MICS] = {7, 6, 1, 0, 3, 2, 5, 4};
#else
// m:    0    1    2    3    4    5    6    7
// MK:   MK3  MK2  MK1  MK8  MK7  MK6  MK5  MK4
static const uint8_t slot_of_mic[NUM_MICS] = {3, 0, 1, 6, 7, 4, 5, 2};
#endif

/* Buffers */
static int32_t dma_buf[BUF_WORDS] __attribute__((aligned(32)));   // DMA target (AXI SRAM via .bss, not DTCM)
static int16_t pcm_block[BLOCK_SAMPLES * NUM_MICS];               // 1 ms of audio: m0 m1 ... m7 m0 ...
static int16_t proc_block[BLOCK_SAMPLES * 2U];                    // 1 ms of processed audio: beam out beam out ...

/* DC blocker state per mic: y[n] = x[n] - x[n-1] + DC_POLE * y[n-1] */
static float dc_x1[NUM_MICS], dc_y1[NUM_MICS];


/* Private functions */

static void cycle_counter_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55;          // unlock (needed on Cortex-M7)
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static void process_block(const int32_t *tdm)   // runs in the DMA interrupt, once per 1 ms
{
    uint32_t start = DWT->CYCCNT;
    const float gain = (float)(1U << CAPTURE_GAIN_BITS) / 256.0f;   // 24-bit counts -> 16-bit counts, + gain

    // DMA wrote this half straight to RAM; drop any stale cached copy before reading it
    // (half is 32-byte aligned and 1536 bytes = 48 cache lines)
    SCB_InvalidateDCache_by_Addr((uint32_t *)tdm, (int32_t)(HALF_WORDS * sizeof(int32_t)));

    for (uint32_t n = 0; n < BLOCK_SAMPLES; n++) {
        for (uint32_t m = 0; m < NUM_MICS; m++) {
            float x = (float)(tdm[n * TDM_SLOTS + slot_of_mic[m]] >> 8);  // 24-bit sample, sign kept
            float y = x - dc_x1[m] + DC_POLE * dc_y1[m];
            dc_x1[m] = x;
            dc_y1[m] = y;

            float s = y * gain;
            if (s > 32767.0f) {
                s = 32767.0f;
                g_clip_count++;
            } else if (s < -32768.0f) {
                s = -32768.0f;
                g_clip_count++;
            }
            pcm_block[n * NUM_MICS + m] = (int16_t)(s + (s >= 0.0f ? 0.5f : -0.5f));   // round, not chop
        }
    }

    beam_push(pcm_block);
    beam_pop(proc_block);           // processed audio, OUT_DELAY samples behind pcm_block
    stream_push(pcm_block, proc_block);
    doa_push(pcm_block);

    g_cb_count++;
    g_proc_cycles = DWT->CYCCNT - start;
}


/* Public functions */

int mic_capture_start(void)
{
    cycle_counter_init();

    // Circular DMA: refills dma_buf forever. Size is in 32-bit words (SAI data size 32).
    if (HAL_SAI_Receive_DMA(&hsai_BlockA1, (uint8_t *)dma_buf, BUF_WORDS) != HAL_OK) {
        return -1;
    }
    return 0;
}


/* HAL callbacks (replace the HAL's empty weak versions) */

void HAL_SAI_RxHalfCpltCallback(SAI_HandleTypeDef *hsai)   // first half of dma_buf is full
{
    if (hsai->Instance == SAI1_Block_A) {
        process_block(&dma_buf[0]);
    }
}

void HAL_SAI_RxCpltCallback(SAI_HandleTypeDef *hsai)       // second half of dma_buf is full
{
    if (hsai->Instance == SAI1_Block_A) {
        process_block(&dma_buf[HALF_WORDS]);
    }
}

void HAL_SAI_ErrorCallback(SAI_HandleTypeDef *hsai)        // e.g. overrun
{
    if (hsai->Instance == SAI1_Block_A) {
        g_sai_err_count++;
    }
}
