/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef FM1_CHERRY_AUDIO_H
#define FM1_CHERRY_AUDIO_H

#include <stdint.h>

#define CHERRY_BRANCHES 8u
#define CHERRY_DROPS 4u
#define CHERRY_VOICES 6u
#define CHERRY_SAMPLE_RATE 44100u
#define CHERRY_LOWEST_NOTE 36u    /* C2 to C7, scientific pitch notation */
#define CHERRY_HIGHEST_NOTE 96u
#define CHERRY_RANGE_AUTO 255u   /* legacy endpoint following the tonic */
#define CHERRY_NOISE_SHAPE_MAX 200u
#define CHERRY_NOISE_ATTACK_DEFAULT 18u
#define CHERRY_NOISE_DECAY_DEFAULT 55u
#define CHERRY_DEFAULT_PARAMS {2, 0, 43, 66, 64, 40, 1}

typedef struct {
    uint8_t key, scale, rain, warmth, decay, memory, running;
} CherryParams;

typedef struct {
    uint32_t start_ms, impact_ms;
    uint8_t branch, strength; /* strength 1..127, zero means empty */
    uint8_t origin;           /* 0 for sky, otherwise source branch plus one */
} CherryDrop;

typedef struct {
    uint32_t now_ms;
    uint32_t hit_ms[CHERRY_BRANCHES];
    uint8_t hit_strength[CHERRY_BRANCHES]; /* zero until the first strike */
    CherryDrop drops[CHERRY_DROPS];
} CherrySnapshot;

/* Initialize before enabling the audio interrupt. One foreground controls
 * producer, one audio producer. Snapshot reads belong in the foreground. */
void cherry_audio_init(uint32_t seed);
void cherry_audio_set(const CherryParams *params);
/* Changes the sound of future strikes. Existing notes retain their timbre. */
void cherry_audio_set_voice(unsigned index);
/* A short branch-panned rustle at each strike. Mix and Tone are percentages. */
void cherry_audio_set_noise(uint8_t mix, uint8_t tone);
/* Per-strike envelope, always before Echo and Reverb. Attack is time to peak;
 * decay is time from peak to -60 dB. Each encoder spans 0..200, with
 * positions 0..100 retaining the timing of older saved blossoms. */
void cherry_audio_set_noise_shape(uint8_t attack, uint8_t decay);
unsigned cherry_audio_noise_attack_ms(unsigned position);
unsigned cherry_audio_noise_decay_ms(unsigned position);
/* AUTO lower/upper follows tonic +48/+72. Relative weights range from 0
 * through 100. Zero mutes that register for rain, including linked drops. */
void cherry_audio_set_range(unsigned low, unsigned high, unsigned low_weight, unsigned high_weight);
/* Pure lookup shared by the UI and synth. A range containing no scale member
 * yields CHERRY_RANGE_AUTO rather than sounding a pitch outside the limits. */
uint8_t cherry_audio_range_note(uint8_t key, uint8_t scale, uint8_t branch, unsigned low, unsigned high);
void cherry_audio_range_notes(uint8_t out[CHERRY_BRANCHES], uint8_t key, uint8_t scale, unsigned low, unsigned high);
void cherry_audio_pluck(uint8_t branch, uint8_t velocity); /* 0..7, 1..127 */
void cherry_audio_render(int32_t *output, uint32_t frames, uint32_t master_q12);
void cherry_audio_snapshot(CherrySnapshot *out);
uint8_t cherry_audio_note(uint8_t key, uint8_t scale, uint8_t branch);
#endif
