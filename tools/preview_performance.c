/* SPDX-License-Identifier: GPL-3.0-only */
/* Render synchronized screen frames and stereo audio from the instrument code.
 * The display consumes one snapshot per frame, like the screen on the FM-1. */
#include "../firmware/src/app/cherry_scene.h"
#include "../firmware/src/dsp/cherry_audio.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { FRAMES_PER_SECOND = 25, SAMPLES_PER_FRAME = CHERRY_SAMPLE_RATE / FRAMES_PER_SECOND };
static uint16_t screen[240 * 240];
static int32_t stereo[256 * 2];
static int16_t pcm[256 * 2];

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    FILE *audio = fopen(argv[1], "wb");
    const int seconds = atoi(argv[2]);
    if (!audio || seconds < 1 || seconds > 600) return 2;
    CherryParams patch = CHERRY_DEFAULT_PARAMS;
    cherry_audio_init(736913u);
    cherry_audio_set(&patch);
    cherry_scene_init();
    for (int frame = 0; frame < seconds * FRAMES_PER_SECOND; ++frame) {
        CherrySnapshot s;
        cherry_audio_snapshot(&s);
        for (unsigned i = 0; i < CHERRY_DROPS; ++i) {
            const CherryDrop *d = &s.drops[i];
            cherry_scene_set_drop(i, d->branch, d->start_ms, d->impact_ms, d->strength, d->origin);
        }
        cherry_scene_draw(screen, s.now_ms, s.hit_ms, s.hit_strength, patch.rain);
        if (fwrite(screen, sizeof(*screen), 240 * 240, stdout) != 240 * 240) return 1;
        for (int remain = SAMPLES_PER_FRAME; remain > 0;) {
            const int block = remain > 256 ? 256 : remain;
            cherry_audio_render(stereo, block, 4096);
            for (int i = 0; i < block * 2; ++i) pcm[i] = (int16_t)(stereo[i] >> 8);
            if (fwrite(pcm, sizeof(*pcm), block * 2, audio) != (size_t)block * 2) return 1;
            remain -= block;
        }
    }
    return fclose(audio) != 0 || fflush(stdout) != 0;
}
