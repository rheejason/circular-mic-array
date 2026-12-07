/*
 * talker.h: decides which DOA estimates the beam and the LED ring follow
 */
#ifndef TALKER_H
#define TALKER_H

#include <stdint.h>

// On every new DOA estimate. Returns 1 if the beam and the LEDs should follow az_deg, 0 to hold.
uint32_t talker_update(float az_deg, uint32_t doa_valid, uint32_t speech, uint32_t now_ms);

/* Debug values and test knobs (Live Expressions) */
extern volatile uint32_t g_talker_need_speech;  // 1: the VAD must say speech too; 0: the DOA energy gate alone
extern volatile uint32_t g_talker_need_two;     // 1: a new direction must be heard twice in a row; 0: follow every one
extern volatile uint32_t g_talker_strays;       // estimates ignored as strays

#endif /* TALKER_H */
