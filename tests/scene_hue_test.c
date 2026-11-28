/* SPDX-License-Identifier: GPL-3.0-only
 * cc -std=c11 -O2 tests/scene_hue_test.c firmware/src/dsp/cherry_audio.c \
 *    firmware/src/dsp/cherry_fx.c -lm -o /tmp/scene_hue && /tmp/scene_hue
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../firmware/src/app/cherry_scene.c"
#include "../firmware/src/dsp/cherry_audio.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
enum { PIXELS = WIDTH * HEIGHT, PERIOD = 65536, SWATCHES = sizeof(canopy) / (sizeof(uint16_t)) };
static uint16_t frame[PIXELS], opening[PIXELS], mask[PIXELS];
static const uint32_t no_hits[8] = {0};
static const uint8_t no_strength[8] = {0};

static unsigned channel(uint16_t wire_color, int c)
{
    unsigned v = (uint16_t)(wire_color >> 8 | wire_color << 8);
    return c == 0 ? v >> 11 : c == 1 ? v >> 5 & 63u : v & 31u;
}

static void palette_cycle(void)
{
    uint16_t first[SWATCHES], last[SWATCHES], next[SWATCHES];
    unsigned changes[SWATCHES] = {0}, largest = 0;
    cherry_scene_init();
    memcpy(first, canopy, sizeof first);
    memcpy(last, first, sizeof last);
    for (uint32_t time = 16; time <= PERIOD; time += 16) {
        update_canopy(time);
        memcpy(next, canopy, sizeof next);
        for (unsigned i = 0; i < SWATCHES; ++i) {
            changes[i] += last[i] != next[i];
            for (int c = 0; c < 3; ++c) {
                unsigned step = abs((int)channel(next[i], c) - (int)channel(last[i], c));
                if (step > largest) largest = step;
            }
        }
        memcpy(last, next, sizeof next);
    }
    CHECK(!memcmp(first, last, sizeof first));
    CHECK(largest <= 1);
    unsigned fewest = changes[0];
    for (unsigned i = 1; i < SWATCHES; ++i)
        if (fewest > changes[i]) fewest = changes[i];
    CHECK(fewest >= 10);
    update_canopy(PERIOD - 1);
    memcpy(next, canopy, sizeof next);
    update_canopy(UINT32_MAX);
    CHECK(!memcmp(next, canopy, sizeof next));
    update_canopy(0);
    CHECK(!memcmp(first, canopy, sizeof first));
    for (uint32_t t = 37; t < PERIOD; t += 29241) {
        update_canopy(t);
        memcpy(next, canopy, sizeof next);
        update_canopy(UINT32_MAX - PERIOD + t + 1u);
        CHECK(!memcmp(next, canopy, sizeof next));
    }
    printf("%d LCD swatches: shortest has %u changes/cycle; max adjacent R/G/B step %u.\n", SWATCHES, fewest, largest);
}

/* Use distinct impossible-for-this-scene colors only to find which rasterized
 * pixels belong to each material. Render the real scene again to measure them. */
enum { GROUND_FLOWER = 1, GROUND_LEAF, FLOWER, LEAF, MOVING_FLOWER, MOVING_LEAF, KINDS };
static void tag(unsigned flower_kind, unsigned leaf_kind)
{
    for (unsigned g = 0; g < COUNT(canopy); ++g) for (unsigned fog = 0; fog < 4; ++fog) {
        canopy[g].leaf[fog] = (uint16_t)(0x100u + leaf_kind);
        for (unsigned i = 0; i < 8; ++i) canopy[g].bloom[fog][i] = (uint16_t)(0x100u + flower_kind);
    }
}

static void fixed_scene(uint32_t t, int tagged)
{
    cherry_scene_init();
    /* Exercise the public frame entry with the rain paused. Repaint its
     * layers at one pose to remove orbit, branch and particle motion. */
    cherry_scene_draw(frame, t, no_hits, no_strength, 0);
    camera_phase = 0;
    yaw_sin = 0;
    yaw_cos = wave(16384u);
    memset(displacement, 0, sizeof displacement);
    memset(depth_buffer, 0, sizeof depth_buffer);
    memset(petals, 0, sizeof petals);
    write_petal = 0;
    new_petal(2, 7600, 231, 0);
    new_petal(5, 6800, 521, 1);
    cherry_scene_set_drop(0, 3, 9750, 10250, 100, 0);
    background();
    if (tagged) tag(GROUND_FLOWER, GROUND_LEAF);
    meadow();
    wood();
    if (tagged) tag(FLOWER, LEAF);
    spray();
    rain_drops(10000, no_hits, no_strength, 75);
    if (tagged) tag(MOVING_FLOWER, MOVING_LEAF);
    falling(10000);
}

static void visible_materials(void)
{
    fixed_scene(0, 1);
    memcpy(mask, frame, sizeof mask);
    fixed_scene(0, 0);
    memcpy(opening, frame, sizeof opening);
    unsigned totals[KINDS] = {0}, changed[KINDS] = {0};
    for (unsigned i = 0; i < PIXELS; ++i) {
        unsigned kind = mask[i] - 0x100u;
        if (kind && kind < KINDS) ++totals[kind];
        CHECK(opening[i] < 0x101u || opening[i] >= 0x100u + KINDS);
    }
    for (unsigned phase = 1; phase <= 8; ++phase) {
        fixed_scene(phase * PERIOD / 8, 0);
        for (unsigned i = 0; i < PIXELS; ++i) {
            if (frame[i] == opening[i]) continue;
            unsigned kind = mask[i] - 0x100u;
            CHECK(kind && kind < KINDS);
            ++changed[kind];
        }
    }
    CHECK(!memcmp(opening, frame, sizeof frame));
    for (int k = 1; k < KINDS; ++k) {
        CHECK(totals[k] && changed[k] >= totals[k] * 2);
        printf("Material %d: %u visible pixels, %u changed readings.\n", k, totals[k], changed[k]);
    }
}

static void paused_clock(void)
{
    int32_t block[2 * 256];
    CherryParams p = CHERRY_DEFAULT_PARAMS;
    p.running = 0;
    cherry_audio_init(57);
    cherry_audio_set(&p);
    cherry_scene_init();
    uint16_t first[SWATCHES];
    memcpy(first, canopy, sizeof first);
    for (unsigned rendered = 0; rendered < 8 * CHERRY_SAMPLE_RATE;) {
        unsigned n = 8 * CHERRY_SAMPLE_RATE - rendered;
        if (n > 256) n = 256;
        cherry_audio_render(block, n, 4096);
        rendered += n;
    }
    CherrySnapshot snap;
    cherry_audio_snapshot(&snap);
    CHECK(snap.now_ms == 8000 && !memcmp(snap.hit_strength, no_strength, sizeof no_strength));
    cherry_scene_draw(frame, snap.now_ms, snap.hit_ms, snap.hit_strength, 0);
    CHECK(memcmp(first, canopy, sizeof first));
}

int main(void)
{
    palette_cycle();
    visible_materials();
    paused_clock();
    puts("Rain Tree canopy hue cycle passed.");
    return 0;
}
