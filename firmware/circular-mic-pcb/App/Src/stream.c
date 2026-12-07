/*
 * stream.c: 1 ms packets of the mics and the processed audio over USB CDC
 * (read on the PC by recorder/index.html and python/tools/stream_rx.py)
 *
 * Packet, little-endian, 972 bytes per ms with STREAM_MICS = 8:
 *   "BEAM"     magic, marks the start of each packet
 *   seq        uint32, +1 per packet; a jump means packets were lost
 *   az_x10     uint16, beam look direction in 0.1 deg, counter-clockwise from mic 0
 *   flags      uint8, bit 0 = speech (VAD), bit 1 = DOA valid, bit 2 = this packet's beam and out are stale
 *              (the main loop fell behind: g_beam_late went up)
 *   n_ch       uint8, channels per sample = STREAM_MICS + 2
 *   pcm        int16 x 48 samples x n_ch: mic 0 .. mic STREAM_MICS-1, beam, out, mic 0, ...
 * The beam and out channels lag the mics by OUT_DELAY samples (array_config.h); the PC shifts them back.
 *
 * The board streams whenever USB is configured; the PC decides when to record. Until a PC program opens the
 * port the ring fills and blocks are dropped (g_stream_drops climbs), which is harmless.
 *
 * Sending: the stream needs ~80 % of what USB full speed can carry, so USB must never sit idle. Each transfer
 * is started from the USB interrupt the moment the last one finishes (stream_tx_done), not from the main loop,
 * which is busy for milliseconds at a time with a beam hop or a DOA update.
 */
#include <string.h>
#include "stream.h"
#include "array_config.h"
#include "usbd_cdc_if.h"
#include "beamformer.h"
#include "vad.h"
#include "doa.h"

#define RING_LEN    32U             // packets in the ring = 32 ms of audio
#define MAX_BATCH   8U              // packets per USB transfer at most
#define MAGIC       0x4D414542U     // bytes "BEAM"

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint16_t az_x10;
    uint8_t  flags;
    uint8_t  n_ch;
    int16_t  pcm[BLOCK_SAMPLES * STREAM_CH];    // mics, beam, out, mics, beam, out, ...
} packet_t;

_Static_assert(sizeof(packet_t) == 12U + 2U * BLOCK_SAMPLES * STREAM_CH, "packet must have no padding");

extern USBD_HandleTypeDef hUsbDeviceFS;

/* Debug values */
volatile uint32_t g_stream_drops;

/* Ring buffer */
static packet_t ring[RING_LEN];
static volatile uint32_t head;      // next slot to fill (interrupt changes this)
static volatile uint32_t tail;      // oldest unsent slot (main loop changes this)
static uint32_t seq;
static volatile uint32_t sending;   // packets in the USB transfer going out now (0 = idle)
static uint32_t late_seen;          // g_beam_late when the last packet was filled


/* Private functions */

static int usb_busy(void)
{
    USBD_CDC_HandleTypeDef *cdc = hUsbDeviceFS.pClassData;
    return cdc == NULL || cdc->TxState != 0;
}

// Send the waiting packets in one transfer: up to MAX_BATCH that sit next to each other in the ring (at the
// end of the ring, the rest goes in the next transfer). Runs only where the USB interrupt cannot cut in:
// inside it, or in stream_task with it masked.
static void send_waiting(void)
{
    uint32_t h = head;
    sending = 0U;
    if (tail == h) {
        return;
    }
    uint32_t n = (h > tail) ? (h - tail) : (RING_LEN - tail);
    if (n > MAX_BATCH) {
        n = MAX_BATCH;
    }
    if (CDC_Transmit_FS((uint8_t *)&ring[tail], (uint16_t)(n * sizeof(packet_t))) == USBD_OK) {
        sending = n;
    }
}


/* Public functions */

void stream_push(const int16_t *mics, const int16_t *proc)
{
    uint32_t next = (head + 1U) % RING_LEN;

    if (next == tail) {             // ring full, drop this block
        g_stream_drops++;
        seq++;
        return;
    }

    packet_t *p = &ring[head];
    p->magic = MAGIC;
    p->seq = seq++;
    p->az_x10 = (uint16_t)(g_beam_az * 10.0f + 0.5f);     // g_beam_az is 0..360 (doa.c wraps it)
    uint32_t late = g_beam_late;                            // beam_pop just ran for this block
    p->flags = (uint8_t)((g_vad_speech ? 1U : 0U) | (g_doa_valid ? 2U : 0U) | (late != late_seen ? 4U : 0U));
    late_seen = late;
    p->n_ch = STREAM_CH;
    for (uint32_t n = 0; n < BLOCK_SAMPLES; n++) {
        int16_t *dst = &p->pcm[n * STREAM_CH];
        memcpy(dst, &mics[n * NUM_MICS], STREAM_MICS * sizeof(int16_t));
        dst[STREAM_MICS]      = proc[2U * n];         // beam
        dst[STREAM_MICS + 1U] = proc[2U * n + 1U];    // out
    }
    __DMB();                        // the packet is complete in memory before the USB interrupt can see it
    head = next;
}

void stream_tx_done(void)
{
    tail = (tail + sending) % RING_LEN;
    send_waiting();
}

void stream_task(void)
{
    if (hUsbDeviceFS.dev_state != USBD_STATE_CONFIGURED) {     // not plugged in
        return;
    }

    // Normally the USB interrupt keeps the transfers going and this only starts them when the ring was
    // empty. A transfer that ended without its callback (USB was reset or replugged) is dropped here.
    HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
    if (sending != 0U && !usb_busy()) {
        tail = (tail + sending) % RING_LEN;
        sending = 0U;
    }
    if (sending == 0U) {
        send_waiting();
    }
    HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
}
