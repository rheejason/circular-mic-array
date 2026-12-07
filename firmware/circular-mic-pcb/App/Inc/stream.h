/*
 * stream.h: 1 ms packets of the mics and the processed audio over USB CDC (read on the PC by recorder/index.html
 * and python/tools/stream_rx.py)
 */
#ifndef INC_STREAM_H_
#define INC_STREAM_H_

#include <stdint.h>

void stream_push(const int16_t *mics, const int16_t *proc);  // add 1 ms: 8 mics + (beam, out) (audio interrupt)
void stream_task(void);                                      // start sending if USB is idle (main loop)
void stream_tx_done(void);                                   // USB transfer finished: send the next (USB interrupt)

/* Debug values (Live Expressions) */
extern volatile uint32_t g_stream_drops; // blocks dropped because the ring was full (expected while no PC app has the port open)

#endif /* INC_STREAM_H_ */
