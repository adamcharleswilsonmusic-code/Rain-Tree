/* SPDX-License-Identifier: GPL-3.0-only */
/* Run the real foreground controls, DSP and scene against a virtual panel. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/src/app/plat.h"

static uint32_t wall_ms, buttons, keys, held, midi, button_lights;
static int32_t detents[NE];
static uint8_t key_lights[NKEYS];
static int32_t clamp(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : x > hi ? hi : x; }
uint32_t plat_ms(void) { return wall_ms; }
uint32_t plat_buttons(void) { return buttons; }
uint32_t plat_keys(void) { return held; }
uint32_t plat_button_presses(void) { uint32_t b = buttons; buttons = 0; return b; }
uint32_t plat_key_presses(void) { uint32_t k = keys; keys = 0; return k; }
int32_t plat_enc(int e) { int32_t n = detents[e]; detents[e] = 0; return n; }
void plat_glow(int on) { assert(!on); }
void plat_led_levels(uint32_t b, const uint8_t levels[NKEYS])
{
    button_lights = b;
    memcpy(key_lights, levels, sizeof key_lights);
}
int plat_midi_in(uint32_t *p)
{
    if (!midi) return 0;
    *p = midi;
    midi = 0;
    return 1;
}
/* NOR model. Any access to the separate panel or project sectors is a bug in
 * a garden save. Page programs can only clear bits until the sector erases. */
static uint8_t flash_pair[8192];
static unsigned erased, fail_header, storage_reads;
static uint8_t *flash_ptr(uint32_t off, uint32_t n)
{
    assert(off >= 0xde000u && off + n <= 0xe0000u);
    return flash_pair + (off - 0xde000u);
}
static int st_read(uint32_t off, void *dst, uint32_t n)
{
    ++storage_reads;
    memcpy(dst, flash_ptr(off, n), n);
    return 0;
}
static int st_erase(uint32_t off)
{
    assert(!(off & 4095u));
    memset(flash_ptr(off, 4096), 0xff, 4096);
    ++erased;
    return 0;
}
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    if (fail_header && !(off & 4095u) && n == 32u) return -1;
    uint8_t *p = flash_ptr(off, n);
    for (unsigned i = 0; i < n; ++i) p[i] &= ((const uint8_t *)src)[i];
    return 0;
}
#include "../firmware/src/storage.c"
int plat_store_load(uint32_t obj, void *dst, uint32_t max) { return st_load(obj, dst, max); }
int plat_store_save(uint32_t obj, const void *src, uint32_t n) { return st_save(obj, src, n); }

#define CV_MAX (240u * 240u)
#define RGB(r, g, b) (((r) >> 3) << 11 | ((g) >> 2) << 5 | ((b) >> 3))
static uint16_t cv_px[CV_MAX];
static int cv_w, cv_h, FONT_S, FONT_B, dma_busy, overlays;
static unsigned drawn_fields;
static char drawn_gesture[24], drawn_attack[12], drawn_decay[12];
static void lcd_sync(void) { dma_busy = 0; }
static void lcd_blit(int x, int y, int w, int h, const uint16_t *pixels)
{
    if (y == 120) lcd_sync();   /* lcd_window waits for the first strip */
    assert(!dma_busy && !x && (y == 0 || y == 120) && w == 240 && h == 120 && pixels == cv_px + 240 * y);
    dma_busy = 1;
}
static void cv_band(int y, int h) { assert(!y && h == 240); }
static void cv_rect(int x, int y, int w, int h, uint16_t color)
{
    assert(!dma_busy && x >= 0 && y >= 151 && x + w <= 240 && y + h <= 240 && color);
    ++overlays;
}
static int text_w(const int *font, const char *s) { (void)font; return (int)strlen(s) * 8; }
static void cv_text(int x, int y, const int *font, const char *s, uint16_t color)
{
    assert(x >= 0 && x + text_w(font, s) <= 240 && y >= 151 && color);
    if (font == &FONT_S && (y == 197 || y == 217)) {
        assert(s[0] < '0' || s[0] > '9');
        ++drawn_fields;
    }
    if (font == &FONT_S && x == 9 && y == 176)
        snprintf(drawn_gesture, sizeof drawn_gesture, "%s", s);
    if (font == &FONT_B && y == 217)
        snprintf(x < 125 ? drawn_attack : drawn_decay, sizeof drawn_attack, "%s", s);
}

#include "../firmware/src/app/cherry_app.c"

static void audio_tick(void)
{
    int32_t out[2u * 256u];
    cherry_audio_render(out, 256u, 2048u);
}

static void render_manual_note(int32_t output[2048])
{
    keys = 1u << 9;
    ui_input_only();
    cherry_audio_render(output, 1024, 2048);
}

/* Home dismisses the front panel immediately, even while an edit or status
 * overlay is on screen. Navigation must not access patch storage. */
static void check_home_preserves_edits(void)
{
    const CherryParams params = cherry_params;
    const uint8_t voice = cherry_voice;
    uint8_t fx[FX_CONTROL_COUNT], range[RANGE_CONTROLS], noise[NOISE_CONTROL_COUNT];
    memcpy(fx, cherry_fx_values, sizeof fx);
    memcpy(range, cherry_range, sizeof range);
    memcpy(noise, cherry_noise, sizeof noise);
    const unsigned reads = storage_reads, erases = erased;

    buttons = 1u << B_HOME;
    ui_input_only();
    assert(cherry_page == PAGE_GARDEN && !hint_label[0]);
    assert(!memcmp(&params, &cherry_params, sizeof params) && voice == cherry_voice);
    assert(!memcmp(fx, cherry_fx_values, sizeof fx));
    assert(!memcmp(range, cherry_range, sizeof range));
    assert(!memcmp(noise, cherry_noise, sizeof noise));
    int previous_overlays = overlays;
    ui_frame();
    assert(overlays == previous_overlays);
    assert(!(button_lights & ((1u << B_GLO) | (1u << B_FX))));
    assert(reads == storage_reads && erases == erased);
}

static void check_saved_fx_audio(void)
{
    enum { frames = 22050 };
    static int32_t wet[frames * 2], comparison[frames * 2];
    for (unsigned pass = 0; pass < 4; ++pass) {
        cherry_app_init(109);
        if (pass == 1) {
            cherry_fx_set(44, 0, 60, 100);
            cherry_fx_set_detail(51, 61, 46, 83);
            cherry_audio_set_noise_shape(134, 172);
        }
        if (pass == 2) {
            buttons = 1u << B_FX;
            detents[EN_K1] = -100;
            ui_input_only();
            detents[EN_SELECT] = 1;
            detents[EN_K1] = -100;
            ui_input_only();
        }
        if (pass == 3) {
            buttons = 1u << B_FX;
            detents[EN_SELECT] = -1;
            detents[EN_K4] = -100;
            ui_input_only();
            assert(cherry_fx_effect == EFFECT_NOISE && cherry_noise[NOISE_DECAY] == 0);
        }
        keys = 1u << 9;
        ui_input_only();
        cherry_audio_render(pass ? comparison : wet, frames, 2048);
        if (pass == 1)
            assert(!memcmp(wet, comparison, sizeof wet));
        if (pass == 2 || pass == 3)
            assert(memcmp(wet, comparison, sizeof wet));
    }
    cherry_app_init(109);
}

static void check_global_page(void)
{
    cherry_app_init(311);
    assert(!memcmp(cherry_range, cherry_range_defaults, RANGE_CONTROLS));
    buttons = 1u << B_FX;
    ui_input_only();
    buttons = 1u << B_GLO;
    ui_input_only();
    assert(cherry_page == PAGE_GLOBAL);
    detents[EN_SELECT] = -(int)cherry_params.key;
    detents[EN_PRESET] = 2;
    ui_input_only();
    assert(cherry_params.key == 0 && cherry_voice == 1);
    assert(cherry_limit(RANGE_LOW) == 48 && cherry_limit(RANGE_HIGH) == 72);
    char value[12];
    cherry_range_readout(value, RANGE_LOW);
    assert(!strcmp(value, "C3"));
    detents[EN_K1] = 13;
    detents[EN_K2] = -50;
    ui_input_only();
    assert(cherry_limit(RANGE_LOW) == 61 && cherry_limit(RANGE_HIGH) == 61);
    assert(cherry_midi_branch(0) == CHERRY_BRANCHES && cherry_midi_branch(127) == CHERRY_BRANCHES);
    midi = 0x643d9009u;
    ui_input_only();
    audio_tick();
    CherrySnapshot empty;
    cherry_audio_snapshot(&empty);
    for (unsigned i = 0; i < CHERRY_BRANCHES; ++i)
        assert(empty.hit_strength[i] == 0);
    ui_frame();
    assert((button_lights & ((1u << B_GLO) | (1u << B_FX))) == 1u << B_GLO);
    detents[EN_K1] = -200;
    detents[EN_K2] = 200;
    detents[EN_K3] = -37;
    detents[EN_K4] = -13;
    ui_input_only();
    const uint8_t wanted[] = {CHERRY_LOWEST_NOTE, CHERRY_HIGHEST_NOTE, 26, 74};
    assert(!memcmp(cherry_range, wanted, RANGE_CONTROLS));
    detents[EN_K1] = 12;
    detents[EN_K2] = -24;
    ui_input_only();
    assert(cherry_range[RANGE_LOW] == CHERRY_RANGE_AUTO && cherry_range[RANGE_HIGH] == CHERRY_RANGE_AUTO);
    detents[EN_SELECT] = 1;
    ui_input_only();
    assert(cherry_limit(RANGE_LOW) == 49 && cherry_limit(RANGE_HIGH) == 73);
    assert(cherry_range[RANGE_LOW_WEIGHT] == 26 && cherry_range[RANGE_HIGH_WEIGHT] == 74);
    detents[EN_SELECT] = -1;
    detents[EN_K1] = -12;
    detents[EN_K2] = 24;
    ui_input_only();
    assert(!memcmp(cherry_range, wanted, RANGE_CONTROLS));
    assert(cherry_midi_branch(0) < CHERRY_BRANCHES && cherry_midi_branch(127) < CHERRY_BRANCHES);
    cherry_range_readout(value, RANGE_HIGH);
    assert(!strcmp(value, "C7"));
    buttons = 1u << B_SAVE;
    ui_input_only();
    detents[EN_K1] = detents[EN_K2] = detents[EN_K3] = detents[EN_K4] = -100;
    ui_input_only();
    assert(cherry_range[RANGE_HIGH] == CHERRY_LOWEST_NOTE && !cherry_range[RANGE_HIGH_WEIGHT]);
    check_home_preserves_edits();
    buttons = 1u << B_GLO;
    ui_input_only();
    buttons = 1u << B_ARP;
    ui_input_only();
    assert(cherry_page == PAGE_GLOBAL && !memcmp(cherry_range, wanted, RANGE_CONTROLS));
    buttons = 1u << B_GLO;
    ui_input_only();
    assert(cherry_page == PAGE_GARDEN);
    buttons = 1u << B_GLO;
    ui_input_only();
    buttons = 1u << B_FX;
    ui_input_only();
    assert(cherry_page == PAGE_FX);
    cherry_app_init(312);
    assert(cherry_page == PAGE_GARDEN && !memcmp(cherry_range, wanted, RANGE_CONTROLS));
    assert(cherry_voice == CHERRY_STARTUP_VOICE);
    int32_t first[2048], reference[2048];
    render_manual_note(first);
    cherry_app_init(312);
    cherry_audio_set_voice(CHERRY_STARTUP_VOICE);
    render_manual_note(reference);
    assert(!memcmp(first, reference, sizeof first));
    cherry_app_init(312);
    buttons = 1u << B_ARP;
    ui_input_only();
    assert(cherry_voice == 1);
    render_manual_note(reference);
    assert(memcmp(first, reference, sizeof first));
    CherryPatch invalid;
    assert(st_load(OBJ_CHERRY, &invalid, sizeof invalid) == sizeof invalid);
    invalid.range[RANGE_LOW] = invalid.range[RANGE_HIGH] + 1;
    assert(st_save(OBJ_CHERRY, &invalid, sizeof invalid) == 0);
    const unsigned last_erase = erased;
    const CherryParams edits = cherry_params;
    buttons = 1u << B_ARP;
    ui_input_only();
    assert(!strcmp(hint_label, "Recall") && !strcmp(hint_value, "No saved blossom"));
    assert(!memcmp(cherry_range, wanted, RANGE_CONTROLS) && !memcmp(&cherry_params, &edits, sizeof edits));
    assert(cherry_voice == 1 && erased == last_erase);
}

/* An identical rain performance must keep its notes, timing and drop paths
 * while all six sounds are selected in the middle of the phrase. */
static void check_rain_through_voice_changes(void)
{
    enum { blocks = 1800 };
    static CherrySnapshot reference[blocks];
    for (unsigned pass = 0; pass < 2; ++pass) {
        cherry_app_init(701);
        cherry_params.rain = cherry_params.memory = 100;
        cherry_audio_set(&cherry_params);
        for (unsigned i = 0; i < blocks; ++i) {
            if (pass && i % 55u == 54u) {
                if (cherry_page == PAGE_GARDEN)
                    buttons = 1u << B_FX;
                detents[EN_SELECT] = 1;
                detents[EN_K1] = 9;
                detents[EN_K3] = -2;
                detents[EN_PRESET] = 1;
                ui_input_only();
            }
            audio_tick();
            if (!pass) {
                cherry_audio_snapshot(&reference[i]);
            } else {
                CherrySnapshot current;
                cherry_audio_snapshot(&current);
                const CherrySnapshot *wanted = &reference[i];
                assert(current.now_ms == wanted->now_ms);
                assert(!memcmp(current.hit_ms, wanted->hit_ms, sizeof current.hit_ms));
                assert(!memcmp(current.hit_strength, wanted->hit_strength, sizeof current.hit_strength));
                for (unsigned j = 0; j < CHERRY_DROPS; ++j) {
                    const CherryDrop *a = &current.drops[j], *b = &wanted->drops[j];
                    assert(a->start_ms == b->start_ms && a->impact_ms == b->impact_ms &&
                           a->branch == b->branch && a->strength == b->strength && a->origin == b->origin);
                }
            }
        }
    }
    assert(reference[blocks - 1].now_ms > 10000);
    unsigned sounded = 0;
    for (unsigned i = 0; i < CHERRY_BRANCHES; ++i)
        sounded += reference[blocks - 1].hit_strength[i] != 0;
    assert(sounded >= 2);
    if (cherry_page == PAGE_FX) {
        buttons = 1u << B_FX;
        ui_input_only();
    }
}

int main(void)
{
    memset(flash_pair, 0xff, sizeof flash_pair);
    cherry_app_init(75);
    buttons = 1u << B_ARP;
    ui_input_only();
    assert(!strcmp(hint_label, "Recall") && !strcmp(hint_value, "No saved blossom"));
    assert(erased == 0u);
    assert(cherry_params.key == 2 && cherry_params.scale == 0 && cherry_params.running);
    assert(cherry_voice == CHERRY_STARTUP_VOICE && !strcmp(cherry_voice_names[cherry_voice], "Silk Bloom"));
    detents[EN_PRESET] = 1;
    ui_input_only();
    assert(cherry_voice == 0 && !strcmp(hint_value, "Rain Resonator"));
    detents[EN_SELECT] = -3;
    detents[EN_ALGO] = -1;
    detents[EN_K1] = -1000;
    detents[EN_K2] = 1000;
    detents[EN_K3] = -3;
    detents[EN_K4] = 4;
    buttons = 1u << B_PLAY;
    ui_input_only();
    assert(cherry_params.key == 11 && cherry_params.scale == 3 && !cherry_params.running);
    assert(cherry_params.rain == 0 && cherry_params.warmth == 100 &&
           cherry_params.decay == 58 && cherry_params.memory == 48);
    buttons = 1u << B_SEL;
    ui_input_only();
    assert(!strcmp(hint_label, "B") && !strcmp(hint_value, "Natural minor"));
    assert(cherry_voice == 0);
    CherryParams original = cherry_params;
    buttons = 1u << B_ARP;
    ui_input_only();
    assert(!strcmp(hint_value, "No saved blossom") && !memcmp(&original, &cherry_params, sizeof original));
    assert(cherry_voice == 0 && !erased);
    check_home_preserves_edits();
    const char *names[] = {"Rain Resonator", "Nylon Harp", "Paper Koto", "Cedar Marimba",
                           "Glass Dew", "Silk Bloom"};
    for (unsigned i = 1; i <= CHERRY_VOICES; ++i) {
        detents[EN_PRESET] = 1;
        ui_input_only();
        assert(cherry_voice == i % CHERRY_VOICES);
        assert(!strcmp(hint_label, "Voice") && !strcmp(hint_value, names[cherry_voice]));
        assert(!memcmp(&original, &cherry_params, sizeof original));
        ui_frame();
    }
    detents[EN_PRESET] = -1;
    ui_input_only();
    assert(cherry_voice == 5 && !strcmp(hint_value, "Silk Bloom"));
    buttons = 1u << B_FX;
    ui_input_only();
    assert(cherry_page == PAGE_FX && !memcmp(cherry_fx_values, cherry_fx_defaults, FX_CONTROL_COUNT));
    detents[EN_PRESET] = 6;
    detents[EN_K1] = 22;
    detents[EN_K2] = -100;
    detents[EN_K3] = 5;
    detents[EN_K4] = -7;
    ui_input_only();
    assert(cherry_fx_effect == 0);
    const uint8_t echo_only[] = {44, 0, 0, 55, 51, 61, 42, 75};
    assert(!memcmp(cherry_fx_values, echo_only, FX_CONTROL_COUNT));
    ui_frame();
    detents[EN_SELECT] = 1;
    detents[EN_K1] = 30;
    detents[EN_K2] = 100;
    detents[EN_K3] = 2;
    detents[EN_K4] = 4;
    ui_input_only();
    assert(cherry_fx_effect == 1);
    const uint8_t desired_fx[] = {44, 0, 60, 100, 51, 61, 46, 83};
    assert(cherry_voice == 5 && !memcmp(cherry_fx_values, desired_fx, FX_CONTROL_COUNT));
    assert(!memcmp(&cherry_params, &original, sizeof original));
    char readout[12];
    cherry_fx_readout(readout, FX_ECHO_TIME);
    assert(!strcmp(readout, "65ms"));
    cherry_fx_readout(readout, FX_REVERB_DECAY);
    assert(!strcmp(readout, "8.0s"));
    cherry_fx_readout(readout, FX_FILTER);
    char expected_filter[12];
    snprintf(expected_filter, sizeof expected_filter, "%uHz", cherry_fx_filter_hz(61));
    assert(!strcmp(readout, expected_filter));
    ui_frame();
    assert(button_lights == 1u << B_FX);
    check_home_preserves_edits();
    buttons = 1u << B_FX;
    ui_input_only();
    assert(cherry_page == PAGE_FX && cherry_fx_effect == EFFECT_REVERB);
    detents[EN_PRESET] = -1;
    ui_input_only();
    assert(cherry_voice == 4 && !strcmp(hint_value, "Glass Dew"));
    detents[EN_PRESET] = 1;
    buttons = 1u << B_FX;
    ui_input_only();
    assert(cherry_page == PAGE_GARDEN && cherry_voice == 5);
    buttons = 1u << B_FX;
    ui_input_only();
    assert(cherry_page == PAGE_FX && cherry_fx_effect == 1);
    detents[EN_SELECT] = 1;
    ui_input_only();
    assert(cherry_fx_effect == EFFECT_NOISE && !memcmp(cherry_noise, cherry_noise_defaults, NOISE_CONTROL_COUNT));
    drawn_fields = 0;
    ui_frame();
    assert(drawn_fields == 4 && !strcmp(drawn_gesture,"FX / Select"));
    assert(!strcmp(drawn_attack,"4ms") && !strcmp(drawn_decay,"144ms"));
    detents[EN_K1] = 17;
    detents[EN_K2] = 21;
    detents[EN_K3] = 8;
    detents[EN_K4] = 9;
    buttons = 1u << B_SEL;
    ui_input_only();
    const uint8_t wanted_noise[] = {34,82,134,172};
    ui_frame();
    char decay_ms[12];
    snprintf(decay_ms, sizeof decay_ms, "%ums", cherry_audio_noise_decay_ms(73));
    assert(!strcmp(drawn_decay,decay_ms) && !strcmp(hint_value,"Natural minor"));
    detents[EN_K3] = detents[EN_K4] = 100;
    ui_input_only();
    ui_frame();
    assert(!strcmp(drawn_attack,"1.00s") && !strcmp(drawn_decay,"4.00s"));
    buttons = 1u << B_SEL;
    detents[EN_K3] = detents[EN_K4] = -100;
    ui_input_only();
    ui_frame();
    assert(!strcmp(drawn_attack,"1ms") && !strcmp(drawn_decay,"12ms") && !strcmp(hint_value,"Natural minor"));
    detents[EN_K3] = detents[EN_K4] = 50;
    ui_input_only();
    ui_frame();
    assert(!strcmp(drawn_attack,"100ms") && !strcmp(drawn_decay,"450ms"));
    detents[EN_K3] = detents[EN_K4] = 1;
    ui_input_only();
    ui_frame();
    assert(!strcmp(drawn_attack,"104ms") && !strcmp(drawn_decay,"469ms"));
    detents[EN_K3] = 16;
    detents[EN_K4] = 35;
    ui_input_only();
    ui_frame();
    assert(!strcmp(drawn_attack,"249ms") && !strcmp(drawn_decay,"2.47s"));
    assert(!memcmp(cherry_noise, wanted_noise, NOISE_CONTROL_COUNT));
    assert(!memcmp(cherry_fx_values, desired_fx, FX_CONTROL_COUNT));
    assert(!memcmp(cherry_range, cherry_range_defaults, RANGE_CONTROLS));
    assert(!memcmp(&cherry_params, &original, sizeof original));
    detents[EN_SELECT] = 1;
    ui_input_only();
    assert(cherry_fx_effect == 0 && !memcmp(&cherry_params, &original, sizeof original));
    buttons = 1u << B_SEL;
    ui_input_only();
    assert(!strcmp(hint_value, "Natural minor") && cherry_noise[NOISE_DECAY] == 172);
    buttons = 1u << B_FX;
    ui_input_only();
    assert(cherry_page == PAGE_GARDEN);

    /* All keys pressed and released between LCD frames still excite all eight strings. */
    keys = (1u << NKEYS) - 1u;
    ui_input_only();
    audio_tick();
    ui_frame();
    assert(!button_lights);
    CherrySnapshot state;
    cherry_audio_snapshot(&state);
    for (unsigned i = 0; i < CHERRY_BRANCHES; ++i) assert(state.hit_strength[i] == 100);
    for (unsigned i = 0; i < NKEYS; ++i) assert(key_lights[i] > 0);

    uint8_t note = cherry_audio_note(11, 3, 4);
    midi = (uint32_t)84 << 24 | (uint32_t)note << 16 | 0x9409u;
    ui_input_only();
    audio_tick();
    cherry_audio_snapshot(&state);
    assert(state.hit_strength[4] == 84);
    uint32_t last_hit = state.hit_ms[4];
    midi = (uint32_t)note << 16 | 0x9409u;
    ui_input_only();
    audio_tick();
    cherry_audio_snapshot(&state);
    assert(state.hit_ms[4] == last_hit);

    /* An erased header cannot authorize erasing foreign data further into
     * either slot. The panel reports the collision without writing. */
    for (unsigned slot = 0; slot < 2; ++slot) {
        unsigned mark = slot * 4096u + 4093u;
        flash_pair[mark] = 0x36;
        buttons = 1u << B_SAVE;
        ui_input_only();
        assert(!erased && !strcmp(hint_label, "Save") && !strcmp(hint_value, "Storage in use") &&
               flash_pair[mark] == 0x36);
        flash_pair[mark] = 0xff;
    }
    buttons = 1u << B_SAVE;
    ui_input_only();
    assert(erased == 1u && !strcmp(hint_label, "Save") && !strcmp(hint_value, "Blossom saved"));
    detents[EN_SELECT] = 2;
    ui_input_only();
    detents[EN_PRESET] = 9;
    buttons = (1u << B_PLAY) | (1u << B_FX);
    detents[EN_K1] = 10;
    ui_input_only();
    assert(cherry_params.key == 1 && cherry_params.running && cherry_voice == 2);
    assert(cherry_fx_values[FX_ECHO_MIX] == 64);
    detents[EN_SELECT] = -1;
    detents[EN_K1] = detents[EN_K2] = -100;
    detents[EN_K3] = detents[EN_K4] = -100;
    buttons = 1u << B_SEL;
    ui_input_only();
    assert(cherry_fx_effect == EFFECT_NOISE && cherry_noise[NOISE_MIX] == 0 && cherry_noise[NOISE_TONE] == 0);
    assert(!cherry_noise[NOISE_ATTACK] && !cherry_noise[NOISE_DECAY] && hint_label[0]);
    check_home_preserves_edits();
    buttons = 1u << B_FX;
    ui_input_only();
    assert(cherry_page == PAGE_FX && cherry_fx_effect == EFFECT_NOISE);
    buttons = 1u << B_ARP;
    ui_input_only();
    assert(cherry_params.key == 11 && !cherry_params.running && cherry_voice == 5);
    assert(cherry_page == PAGE_FX && !strcmp(hint_label, "Recall") && !strcmp(hint_value, "Blossom loaded"));
    assert(!memcmp(cherry_fx_values, desired_fx, FX_CONTROL_COUNT));
    assert(!memcmp(cherry_noise, wanted_noise, NOISE_CONTROL_COUNT));
    cherry_voice = 3;
    cherry_app_init(76);
    assert(cherry_params.key == 11 && !cherry_params.running && cherry_voice == 5);
    assert(cherry_page == PAGE_GARDEN && !memcmp(cherry_fx_values, desired_fx, FX_CONTROL_COUNT));
    assert(!memcmp(cherry_noise, wanted_noise, NOISE_CONTROL_COUNT));
    int32_t from_boot[2048], expected[2048], changed[2048];
    render_manual_note(from_boot);
    cherry_app_init(76);
    cherry_audio_set_voice(5);
    cherry_audio_set_noise(34, 82);
    cherry_audio_set_noise_shape(134, 172);
    render_manual_note(expected);
    assert(!memcmp(from_boot, expected, sizeof from_boot));
    cherry_app_init(76);
    buttons = 1u << B_FX;
    detents[EN_SELECT] = -1;
    detents[EN_K1] = -100;
    ui_input_only();
    render_manual_note(changed);
    assert(cherry_fx_effect == EFFECT_NOISE && cherry_noise[NOISE_MIX] == 0 &&
           memcmp(from_boot, changed, sizeof from_boot));
    cherry_app_init(76);
    detents[EN_PRESET] = 1;
    ui_input_only();
    render_manual_note(changed);
    assert(cherry_voice == 0 && memcmp(from_boot, changed, sizeof from_boot));
    cherry_app_init(76);
    detents[EN_PRESET] = 1;
    ui_input_only();
    buttons = 1u << B_ARP;
    ui_input_only();
    render_manual_note(from_boot);
    assert(!memcmp(from_boot, expected, sizeof from_boot));
    check_saved_fx_audio();
    detents[EN_SELECT] = 1;
    fail_header = 1;
    buttons = 1u << B_SAVE;
    ui_input_only();
    assert(!strcmp(hint_value, "Write failed"));
    assert(cherry_patch_load() && cherry_params.key == 11);
    fail_header = 0;
    detents[EN_SELECT] = 1;
    buttons = 1u << B_SAVE;
    ui_input_only();
    assert(!strcmp(hint_value, "Blossom saved") && cherry_patch_load() && cherry_params.key == 0);
    CherryPatch bad = {CHERRY_PATCH_MAGIC, 10u, cherry_params, 0, {0}, {CHERRY_RANGE_AUTO,CHERRY_RANGE_AUTO,100,100}, {0}, {0}};
    bad.params.key = 13u;
    assert(st_save(OBJ_CHERRY, &bad, sizeof bad) == 0);
    assert(!cherry_patch_load() && cherry_params.key == 0);
    bad.params.key = 7;
    bad.voice = CHERRY_VOICES;
    assert(st_save(OBJ_CHERRY, &bad, sizeof bad) == 0);
    assert(!cherry_patch_load() && cherry_voice == 5 && cherry_params.key == 0);
    bad.voice = 4;
    bad.fx[FX_REVERB_DECAY] = 101;
    assert(st_save(OBJ_CHERRY, &bad, sizeof bad) == 0);
    assert(!cherry_patch_load() && cherry_voice == 5 && cherry_params.key == 0);
    bad.fx[FX_REVERB_DECAY] = 55;
    bad.fx[FX_WIDTH] = 103;
    assert(st_save(OBJ_CHERRY, &bad, sizeof bad) == 0);
    assert(!cherry_patch_load() && cherry_voice == 5 && cherry_params.key == 0);

    bad.fx[FX_WIDTH] = 75;
    bad.noise[NOISE_TONE] = 103;
    assert(st_save(OBJ_CHERRY, &bad, sizeof bad) == 0);
    assert(!cherry_patch_load() && !memcmp(cherry_noise, wanted_noise, NOISE_CONTROL_COUNT));
    bad.noise[NOISE_TONE] = 17;
    bad.noise[NOISE_DECAY] = 201;
    assert(st_save(OBJ_CHERRY, &bad, sizeof bad) == 0);
    assert(!cherry_patch_load() && !memcmp(cherry_noise, wanted_noise, NOISE_CONTROL_COUNT));
    bad.version = 9u;
    bad.noise[NOISE_DECAY] = 101;
    assert(st_save(OBJ_CHERRY, &bad, sizeof bad) == 0);
    assert(!cherry_patch_load() && !memcmp(cherry_noise, wanted_noise, NOISE_CONTROL_COUNT));
    /* Every attack/decay position saved by v9, including odd positions. */
    for (unsigned pos = 0; pos <= 100u; ++pos) {
        bad.noise[NOISE_ATTACK] = (uint8_t)pos;
        bad.noise[NOISE_DECAY] = (uint8_t)pos;
        assert(st_save(OBJ_CHERRY, &bad, sizeof bad) == 0);
        assert(cherry_patch_load());
        assert(cherry_noise[NOISE_ATTACK] == pos && cherry_noise[NOISE_DECAY] == pos);
        assert(cherry_audio_noise_attack_ms(pos) == 1u + (99u * pos * pos + 5000u) / 10000u);
        assert(cherry_audio_noise_decay_ms(pos) == 12u + (438u * pos * pos + 5000u) / 10000u);
    }
    uint8_t routed_blossom[] = {'C','H','R','Y',8, 9,3,77,61,33,100,1, 4, 21,65,12,32,41,75,42,75, 48,79,24,63, 26,71,39,0,0,0,0};
    const uint8_t routing_migration[] = {26,71,39,CHERRY_NOISE_DECAY_DEFAULT};
    for (unsigned route = 0; route < 2; ++route) {
        routed_blossom[28] = (uint8_t)route;
        assert(st_save(OBJ_CHERRY, routed_blossom, sizeof routed_blossom) == 0);
        cherry_app_init(77);
        buttons = 1u << B_ARP; ui_input_only();
        assert(cherry_voice == 4 && !memcmp(cherry_noise, routing_migration, NOISE_CONTROL_COUNT));
    }
    const uint8_t shaped_blossom[] = {'C','H','R','Y',7, 9,3,77,61,33,100,1, 4, 21,65,12,32,41,75,42,75, 48,79,24,63, 26,71,39,84,1,0,0};
    assert(st_save(OBJ_CHERRY, shaped_blossom, sizeof shaped_blossom) == 0);
    cherry_app_init(77);
    buttons = 1u << B_ARP; ui_input_only();
    const uint8_t migrated_shape[] = {26,71,39,84};
    assert(cherry_voice == 4 && !memcmp(cherry_noise, migrated_shape, NOISE_CONTROL_COUNT));
    const uint8_t noise_blossom[] = {'C','H','R','Y',6, 9,3,77,61,33,100,1, 4, 21,65,12,32,41,75,42,75, 48,79,24,63, 26,71,0};
    assert(st_save(OBJ_CHERRY, noise_blossom, sizeof noise_blossom) == 0);
    cherry_app_init(77);
    assert(cherry_voice == CHERRY_STARTUP_VOICE);
    buttons = 1u << B_ARP; ui_input_only();
    const uint8_t migrated_noise[] = {26,71,CHERRY_NOISE_ATTACK_DEFAULT,CHERRY_NOISE_DECAY_DEFAULT};
    assert(cherry_voice == 4 && !memcmp(cherry_noise, migrated_noise, NOISE_CONTROL_COUNT));
    const uint8_t range_blossom[] = {'C','H','R','Y',5, 9,3,77,61,33,100,1, 4, 21,65,12,32,41,75,42,75, 48,79,24,63, 0,0,0};
    assert(st_save(OBJ_CHERRY, range_blossom, sizeof range_blossom) == 0);
    cherry_app_init(77);
    assert(cherry_voice == CHERRY_STARTUP_VOICE);
    buttons = 1u << B_ARP; ui_input_only();
    assert(cherry_voice == 4 && cherry_range[RANGE_HIGH] == 79 && cherry_range[RANGE_LOW_WEIGHT] == 24);
    assert(!memcmp(cherry_noise, cherry_noise_defaults, NOISE_CONTROL_COUNT));
    const uint8_t details_garden[] = {'C','H','R','Y',4, 9,3,77,61,33,100,1, 4, 21,65,12,32,41,75,42,75, 0,0,0};
    const uint8_t restored_fx[] = {21,65,12,32,41,75,42,75};
    assert(st_save(OBJ_CHERRY, details_garden, sizeof details_garden) == 0);
    cherry_app_init(77);
    assert(cherry_voice == CHERRY_STARTUP_VOICE);
    buttons = 1u << B_ARP; ui_input_only();
    assert(cherry_voice == 4 && !memcmp(cherry_fx_values, restored_fx, FX_CONTROL_COUNT));
    assert(!memcmp(cherry_noise, cherry_noise_defaults, NOISE_CONTROL_COUNT));
    assert(!memcmp(cherry_range, cherry_range_defaults, RANGE_CONTROLS));
    const uint8_t old_fx_garden[] = {'C','H','R','Y',3, 9,3,77,61,33,100,1, 4, 21,65,12,32, 0,0,0};
    assert(st_save(OBJ_CHERRY, old_fx_garden, sizeof old_fx_garden) == 0);
    cherry_app_init(77);
    assert(cherry_voice == CHERRY_STARTUP_VOICE);
    buttons = 1u << B_ARP; ui_input_only();
    assert(cherry_voice == 4 && !memcmp(cherry_fx_values, restored_fx, FX_CONTROL_COUNT));
    assert(!memcmp(cherry_noise, cherry_noise_defaults, NOISE_CONTROL_COUNT));
    assert(!memcmp(cherry_range, cherry_range_defaults, RANGE_CONTROLS));
    const uint8_t voice_garden[] = {'C','H','R','Y',2, 9,3,77,61,33,100,1, 4,0,0,0};
    assert(st_save(OBJ_CHERRY, voice_garden, sizeof voice_garden) == 0);
    cherry_app_init(77);
    assert(cherry_voice == CHERRY_STARTUP_VOICE);
    buttons = 1u << B_ARP; ui_input_only();
    assert(cherry_voice == 4 && !memcmp(cherry_fx_values, cherry_fx_defaults, FX_CONTROL_COUNT));
    assert(!memcmp(cherry_noise, cherry_noise_defaults, NOISE_CONTROL_COUNT));
    assert(!memcmp(cherry_range, cherry_range_defaults, RANGE_CONTROLS));
    /* This is the exact 12-byte layout shipped with the single-voice firmware. */
    const uint8_t old_garden[] = {'C','H','R','Y',1, 9,3,77,61,33,100,1};
    assert(st_save(OBJ_CHERRY, old_garden, sizeof old_garden) == 0);
    cherry_app_init(77);
    assert(cherry_voice == CHERRY_STARTUP_VOICE);
    buttons = 1u << B_ARP; ui_input_only();
    const CherryParams restored = {9,3,77,61,33,100,1};
    assert(!memcmp(&cherry_params, &restored, sizeof restored) && cherry_voice == 0);
    assert(!memcmp(cherry_noise, cherry_noise_defaults, NOISE_CONTROL_COUNT));
    assert(!memcmp(cherry_fx_values, cherry_fx_defaults, FX_CONTROL_COUNT));
    assert(!memcmp(cherry_range, cherry_range_defaults, RANGE_CONTROLS));
    check_rain_through_voice_changes();
    check_global_page();

    /* An old hint stays expired through the millisecond clock wrap. */
    wall_ms = UINT32_MAX - 400u;
    cherry_show_tuning();
    ui_frame();
    int count = overlays;
    wall_ms += 1600u;
    ui_frame();
    assert(overlays == count);
    wall_ms = UINT32_MAX - 390u;
    ui_frame();
    assert(overlays == count);
    keys = buttons = 1u;
    detents[EN_SELECT] = 3;
    midi = 0x7f369009u;
    ui_discard_input();
    assert(!keys && !buttons && !detents[EN_SELECT] && !midi);
    puts("Panel controls, saved patch, manual strikes, status and LEDs passed.");
}
