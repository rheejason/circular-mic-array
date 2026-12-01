/*
 * stream.h: 1 ms packets of all 8 mics over USB CDC (read on the PC by python/tools/stream_rx.py)
 */
#ifndef INC_STREAM_H_
#define INC_STREAM_H_

#include <stdint.h>

void stream_push(const int16_t *block);  // add 1 ms of the 8 mics (called from the audio interrupt)
void stream_task(void);                  // send waiting packets over USB (called from the main loop)

/* Debug values (Live Expressions) */
extern volatile uint32_t g_stream_drops; // blocks dropped because the ring was full (should be 0)

#endif /* INC_STREAM_H_ */
