/*
 * talker.c: decides which DOA estimates the beam and the LED ring follow
 *
 * doa.c gives an estimate every 96 ms. It is followed only if both hold:
 *   1. Someone is talking: doa.c's energy gate passed (10 dB above its floor) and the VAD says speech.
 *      The DOA floor rises only 0.5 dB/s, so a noise that has just started (a fan) passes that gate for many
 *      seconds; the VAD's floor catches up in 1.5 s.
 *   2. It is not a stray: it is within TALK_AGREE_DEG of the talker already being followed, or of the
 *      estimate just before it. So a talker who keeps talking or shifts is followed at once, a new direction
 *      is followed once it has been heard twice in a row (one update, ~96 ms, later), and a single stray
 *      estimate (a reflection, a side peak of the SRP map, a click, two people at once) moves nothing.
 * Rule 2 is the "hold / median over recent DOAs" fix in notes §6.5, in its simplest form.
 */
#include <math.h>
#include "talker.h"

#define TALK_AGREE_DEG  30.0f   // two estimates this close are the same talker
#define TALK_PAIR_MS    250U    // "just before" = at most this much earlier (updates are 96 ms apart)
#define TALK_KEEP_MS    1000U   // the followed talker stays current this long after its last estimate

volatile uint32_t g_talker_need_speech = 1;
volatile uint32_t g_talker_need_two = 1;
volatile uint32_t g_talker_strays;

static float    follow_az;      // the talker being followed (deg)
static uint32_t follow_ms;      // when it was last followed
static uint32_t have_follow;
static float    prev_az;        // the last estimate that passed rule 1
static uint32_t prev_ms;
static uint32_t have_prev;

// Angle between two directions, 0..180 deg
static float ang_dist(float a, float b)
{
    float d = fmodf(fabsf(a - b), 360.0f);
    return (d > 180.0f) ? 360.0f - d : d;
}

uint32_t talker_update(float az_deg, uint32_t doa_valid, uint32_t speech, uint32_t now_ms)
{
    // 1. Someone is talking
    if (!doa_valid || (g_talker_need_speech && !speech)) {
        return 0U;
    }

    // 2. Same direction as the current talker, or as the estimate just before
    uint32_t near_follow = have_follow && (now_ms - follow_ms < TALK_KEEP_MS)
                           && ang_dist(az_deg, follow_az) < TALK_AGREE_DEG;
    uint32_t near_prev = have_prev && (now_ms - prev_ms < TALK_PAIR_MS)
                         && ang_dist(az_deg, prev_az) < TALK_AGREE_DEG;
    prev_az = az_deg;
    prev_ms = now_ms;
    have_prev = 1U;

    if (g_talker_need_two && !near_follow && !near_prev) {
        g_talker_strays++;
        return 0U;
    }
    follow_az = az_deg;
    follow_ms = now_ms;
    have_follow = 1U;
    return 1U;
}
