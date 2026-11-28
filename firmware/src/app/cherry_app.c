/* SPDX-License-Identifier: GPL-3.0-only */
/* The foreground owns the panel and screen. The audio interrupt owns the
 * rain clock, airborne drops and strike timestamps. */
#include "plat.h"
#include "cherry_scene.h"
#include "../dsp/cherry_audio.h"
#include "../dsp/cherry_fx.h"

static CherryParams cherry_params;
static uint8_t cherry_voice;
static const char *const cherry_voice_names[] = {
    "Rain Resonator", "Nylon Harp", "Paper Koto", "Cedar Marimba", "Glass Dew", "Silk Bloom"
};
enum { CHERRY_STARTUP_VOICE = 5 };  /* Silk Bloom; stored preset numbers stay stable. */
_Static_assert(sizeof cherry_voice_names / sizeof cherry_voice_names[0] == CHERRY_VOICES,
               "each voice needs a display name");
static const char *const cherry_roots[] = {
    "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"
};
static const char *const cherry_scales[] = {
    "Major pentatonic", "Minor pentatonic", "Major", "Natural minor"
};
static const char *const cherry_knobs[] = {"Rain", "Warmth", "Decay", "Memory"};
/* Keep the first four settings in v3 garden order. */
enum { FX_ECHO_MIX, FX_ECHO_TIME, FX_REVERB_MIX, FX_REVERB_DECAY,
       FX_FEEDBACK, FX_FILTER, FX_DAMPING, FX_WIDTH, FX_CONTROL_COUNT };
static const uint8_t cherry_fx_defaults[FX_CONTROL_COUNT] = {0, 45, 0, 55, 41, 75, 42, 75};
static const uint8_t cherry_fx_knobs[2][4] = {
    {FX_ECHO_MIX, FX_ECHO_TIME, FX_FEEDBACK, FX_FILTER},
    {FX_REVERB_MIX, FX_REVERB_DECAY, FX_DAMPING, FX_WIDTH}
};
static const char *const cherry_fx_labels[2][4] = {
    {"Mix", "Time", "Feedback", "Filter"},
    {"Mix", "Decay", "Damping", "Width"}
};
static uint8_t cherry_fx_values[FX_CONTROL_COUNT];
enum { EFFECT_ECHO, EFFECT_REVERB, EFFECT_NOISE, EFFECT_COUNT };
enum { NOISE_MIX, NOISE_TONE, NOISE_ATTACK, NOISE_DECAY, NOISE_CONTROL_COUNT };
static const uint8_t cherry_noise_defaults[NOISE_CONTROL_COUNT] = {
    0, 40, CHERRY_NOISE_ATTACK_DEFAULT, CHERRY_NOISE_DECAY_DEFAULT
};
static uint8_t cherry_noise[NOISE_CONTROL_COUNT];
enum { PAGE_GARDEN, PAGE_FX, PAGE_GLOBAL };
static uint8_t cherry_page, cherry_fx_effect;
enum { RANGE_LOW, RANGE_HIGH, RANGE_LOW_WEIGHT, RANGE_HIGH_WEIGHT, RANGE_CONTROLS };
static const uint8_t cherry_range_defaults[RANGE_CONTROLS] = {CHERRY_RANGE_AUTO, CHERRY_RANGE_AUTO, 100, 100};
static uint8_t cherry_range[RANGE_CONTROLS];
static char hint_label[24], hint_value[24];
static uint32_t hint_started;

typedef struct {
    uint32_t magic;
    uint8_t version;
    CherryParams params;
    uint8_t voice, fx[FX_CONTROL_COUNT], range[RANGE_CONTROLS], noise[NOISE_CONTROL_COUNT], reserved[3];
} CherryPatch;

#define CHERRY_PATCH_MAGIC 0x59524843u /* "CHRY" */
#define CHERRY_PATCH_V1_BYTES 12
#define CHERRY_PATCH_V2_BYTES 16
#define CHERRY_PATCH_V3_BYTES 20
#define CHERRY_PATCH_V4_BYTES 24
#define CHERRY_PATCH_V5_V6_BYTES 28
_Static_assert(sizeof(CherryParams) == 7 && sizeof(CherryPatch) == 32,
               "the saved garden layout is shared across firmware releases");

static int cherry_patch_load(void)
{
    CherryPatch patch = {0};
    int size = plat_store_load(OBJ_CHERRY, &patch, sizeof patch);
    if (patch.magic != CHERRY_PATCH_MAGIC)
        return 0;
    if (patch.version == 1u && size == CHERRY_PATCH_V1_BYTES) {
        patch.voice = 0;
    } else if (!((patch.version == 2u && size == CHERRY_PATCH_V2_BYTES) ||
                 (patch.version == 3u && size == CHERRY_PATCH_V3_BYTES) ||
                 (patch.version == 4u && size == CHERRY_PATCH_V4_BYTES) ||
                 ((patch.version == 5u || patch.version == 6u) && size == CHERRY_PATCH_V5_V6_BYTES) ||
                 (patch.version >= 7u && patch.version <= 10u && size == (int)sizeof patch))) {
        return 0;
    }
    if (patch.voice >= CHERRY_VOICES)
        return 0;
    /* v7 stored decay here, with a routing flag in the following byte.
     * v8 used the decay byte itself for routing. */
    if (patch.version == 7u && patch.reserved[0] > 1u)
        return 0;
    if (patch.version == 8u) {
        if (patch.noise[NOISE_DECAY] > 1u)
            return 0;
        patch.noise[NOISE_DECAY] = CHERRY_NOISE_DECAY_DEFAULT;
    }
    for (unsigned i = 0; i < NOISE_CONTROL_COUNT; ++i) {
        if (patch.version < 6u || (patch.version == 6u && i >= NOISE_ATTACK))
            patch.noise[i] = cherry_noise_defaults[i];
        unsigned maximum = patch.version >= 10u && i >= NOISE_ATTACK ? CHERRY_NOISE_SHAPE_MAX : 100u;
        if (patch.noise[i] > maximum)
            return 0;
    }
    for (unsigned i = 0; i < FX_CONTROL_COUNT; ++i) {
        if (patch.version < 3u || (patch.version == 3u && i >= FX_FEEDBACK))
            patch.fx[i] = cherry_fx_defaults[i];
        if (patch.fx[i] > 100u)
            return 0;
    }
    const CherryParams *p = &patch.params;
    if (p->key >= 12u || p->scale >= 4u || p->running > 1u ||
        p->rain > 100u || p->warmth > 100u || p->decay > 100u || p->memory > 100u)
        return 0;
    if (patch.version < 5u) {
        for (unsigned i = 0; i < RANGE_CONTROLS; ++i)
            patch.range[i] = cherry_range_defaults[i];
    } else {
        unsigned low = patch.range[RANGE_LOW], high = patch.range[RANGE_HIGH];
        if (!(low == CHERRY_RANGE_AUTO && high == CHERRY_RANGE_AUTO) &&
            (low < CHERRY_LOWEST_NOTE || high > CHERRY_HIGHEST_NOTE || low > high))
            return 0;
        if (patch.range[RANGE_LOW_WEIGHT] > 100u || patch.range[RANGE_HIGH_WEIGHT] > 100u)
            return 0;
    }
    cherry_params = *p;
    cherry_voice = patch.voice;
    for (unsigned i = 0; i < FX_CONTROL_COUNT; ++i)
        cherry_fx_values[i] = patch.fx[i];
    for (unsigned i = 0; i < RANGE_CONTROLS; ++i)
        cherry_range[i] = patch.range[i];
    for (unsigned i = 0; i < NOISE_CONTROL_COUNT; ++i)
        cherry_noise[i] = patch.noise[i];
    return 1;
}

static void cherry_apply_fx(void)
{
    cherry_fx_set(cherry_fx_values[FX_ECHO_MIX], cherry_fx_values[FX_ECHO_TIME],
                  cherry_fx_values[FX_REVERB_MIX], cherry_fx_values[FX_REVERB_DECAY]);
    cherry_fx_set_detail(cherry_fx_values[FX_FEEDBACK], cherry_fx_values[FX_FILTER],
                         cherry_fx_values[FX_DAMPING], cherry_fx_values[FX_WIDTH]);
}

static void cherry_apply_noise(void)
{
    cherry_audio_set_noise(cherry_noise[NOISE_MIX], cherry_noise[NOISE_TONE]);
    cherry_audio_set_noise_shape(cherry_noise[NOISE_ATTACK], cherry_noise[NOISE_DECAY]);
}

static void cherry_apply_range(void)
{
    cherry_audio_set_range(cherry_range[RANGE_LOW], cherry_range[RANGE_HIGH],
                           cherry_range[RANGE_LOW_WEIGHT], cherry_range[RANGE_HIGH_WEIGHT]);
}

static uint8_t cherry_limit(unsigned bound)
{
    if (cherry_range[bound] != CHERRY_RANGE_AUTO)
        return cherry_range[bound];
    return cherry_audio_note(cherry_params.key, cherry_params.scale, bound == RANGE_LOW ? 0 : CHERRY_BRANCHES - 1u);
}

static void cherry_adjust_range(unsigned control, int delta)
{
    if (control <= RANGE_HIGH) {
        int low = cherry_limit(RANGE_LOW), high = cherry_limit(RANGE_HIGH);
        int next = control == RANGE_LOW ? clamp(low + delta, CHERRY_LOWEST_NOTE, high)
                                        : clamp(high + delta, low, CHERRY_HIGHEST_NOTE);
        if (next != (control == RANGE_LOW ? low : high)) {
            cherry_range[RANGE_LOW] = (uint8_t)(control == RANGE_LOW ? next : low);
            cherry_range[RANGE_HIGH] = (uint8_t)(control == RANGE_HIGH ? next : high);
            if (cherry_range[RANGE_LOW] == cherry_audio_note(cherry_params.key, cherry_params.scale, 0) &&
                cherry_range[RANGE_HIGH] == cherry_audio_note(cherry_params.key, cherry_params.scale, CHERRY_BRANCHES - 1u))
                cherry_range[RANGE_LOW] = cherry_range[RANGE_HIGH] = CHERRY_RANGE_AUTO;
        }
    } else {
        cherry_range[control] = (uint8_t)clamp(cherry_range[control] + 2 * delta, 0, 100);
    }
}

static uint8_t cherry_branch_pitch(unsigned branch)
{
    return cherry_audio_range_note(cherry_params.key, cherry_params.scale, (uint8_t)branch,
                                   cherry_range[RANGE_LOW], cherry_range[RANGE_HIGH]);
}
/* Copy status strings because the update countdown and knob values live on
 * their callers' stacks. The idle screen is the entire garden. */
static void cherry_copy_hint(char dst[24], const char *src)
{
    unsigned i = 0;
    while (i < 23u && src[i]) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = 0;
}

static void ui_say(const char *label, const char *detail)
{
    cherry_copy_hint(hint_label, label);
    cherry_copy_hint(hint_value, detail);
    hint_started = plat_ms();
}

static void cherry_show_tuning(void)
{
    ui_say(cherry_roots[cherry_params.key], cherry_scales[cherry_params.scale]);
}

static unsigned cherry_wrap(int value, int count)
{
    int wrapped = value % count;
    return (unsigned)(wrapped < 0 ? wrapped + count : wrapped);
}

/* The front panel uses whole values with at most four digits. */
static void cherry_number(char result[12], unsigned value, const char *unit)
{
    unsigned divisor = 1, n = 0;
    while (value / divisor >= 10u)
        divisor *= 10u;
    do {
        result[n++] = (char)('0' + value / divisor);
        value %= divisor;
        divisor /= 10u;
    } while (divisor);
    while (*unit)
        result[n++] = *unit++;
    result[n] = 0;
}

static void cherry_duration(char value[12], unsigned ms)
{
    if (ms < 1000u) {
        cherry_number(value, ms, "ms");
        return;
    }
    unsigned hundredths = (ms + 5u) / 10u;
    char fraction[] = {'.', (char)('0' + hundredths / 10u % 10u),
                       (char)('0' + hundredths % 10u), 's', 0};
    cherry_number(value, hundredths / 100u, fraction);
}

static void cherry_fx_readout(char value[12], unsigned control)
{
    unsigned setting = cherry_fx_values[control];
    if (control == FX_ECHO_TIME) {
        cherry_number(value, cherry_fx_delay_ms(setting), "ms");
    } else if (control == FX_REVERB_DECAY) {
        unsigned tenths = (cherry_fx_decay_ms(setting) + 50u) / 100u;
        char fraction[4] = {'.', (char)('0' + tenths % 10u), 's', 0};
        cherry_number(value, tenths / 10u, fraction);
    } else if (control == FX_FILTER) {
        cherry_number(value, cherry_fx_filter_hz(setting), "Hz");
    } else {
        cherry_number(value, setting, "%");
    }
}

static void cherry_range_readout(char value[12], unsigned control)
{
    if (control <= RANGE_HIGH) {
        unsigned midi = cherry_limit(control), n = 0;
        const char *name = cherry_roots[midi % 12u];
        while (*name)
            value[n++] = *name++;
        value[n++] = (char)('0' + midi / 12u - 1u);
        value[n] = 0;
    } else {
        cherry_number(value, cherry_range[control], "%");
    }
}

static void cherry_adjust_controls(void)
{
    int root = plat_enc(EN_SELECT), scale = plat_enc(EN_ALGO);
    if (cherry_page == PAGE_FX && root) {
        cherry_fx_effect = (uint8_t)cherry_wrap((int)cherry_fx_effect + root % EFFECT_COUNT, EFFECT_COUNT);
        hint_label[0] = 0;
        root = 0;
    }
    int changed = root || scale;
    if (changed) {
        cherry_params.key = (uint8_t)cherry_wrap((int)cherry_params.key + root, 12);
        cherry_params.scale = (uint8_t)cherry_wrap((int)cherry_params.scale + scale, 4);
        cherry_show_tuning();
    }
    int preset = plat_enc(EN_PRESET);
    if (preset) {
        cherry_voice = (uint8_t)cherry_wrap((int)cherry_voice + preset % (int)CHERRY_VOICES,
                                            CHERRY_VOICES);
        cherry_audio_set_voice(cherry_voice);
        ui_say("Voice", cherry_voice_names[cherry_voice]);
    }
    uint8_t *const knobs[] = {&cherry_params.rain, &cherry_params.warmth,
                              &cherry_params.decay, &cherry_params.memory};
    int fx_changed = 0, range_changed = 0, noise_changed = 0;
    for (unsigned i = 0; i < 4u; ++i) {
        int delta = plat_enc(EN_K1 + (int)i);
        if (!delta)
            continue;
        if (cherry_page == PAGE_FX && cherry_fx_effect == EFFECT_NOISE) {
            int maximum = i >= NOISE_ATTACK ? CHERRY_NOISE_SHAPE_MAX : 100u;
            cherry_noise[i] = (uint8_t)clamp(cherry_noise[i] + 2 * delta, 0, maximum);
            noise_changed = 1;
            continue;
        }
        if (cherry_page == PAGE_GLOBAL) {
            cherry_adjust_range(i, delta);
            range_changed = 1;
            continue;
        }
        uint8_t *value = cherry_page == PAGE_FX ? &cherry_fx_values[cherry_fx_knobs[cherry_fx_effect][i]] : knobs[i];
        *value = (uint8_t)clamp(*value + 2 * delta, 0, 100);
        if (cherry_page == PAGE_FX) {
            fx_changed = 1;
        } else {
            char number[12];
            cherry_number(number, *value, "%");
            ui_say(cherry_knobs[i], number);
            changed = 1;
        }
    }
    if (changed)
        cherry_audio_set(&cherry_params);
    if (fx_changed)
        cherry_apply_fx();
    if (range_changed)
        cherry_apply_range();
    if (noise_changed)
        cherry_apply_noise();
}

static unsigned cherry_key_branch(unsigned key)
{
    return key * CHERRY_BRANCHES / NKEYS;
}

static unsigned cherry_midi_branch(int note)
{
    const int low = cherry_branch_pitch(0);
    if (low == CHERRY_RANGE_AUTO)
        return CHERRY_BRANCHES;
    const int high = cherry_branch_pitch(CHERRY_BRANCHES - 1u);
    while (note < low && note + 12 <= high) note += 12;
    while (note > high && note - 12 >= low) note -= 12;
    unsigned best = 0;
    int best_distance = 128;
    for (unsigned i = 0; i < CHERRY_BRANCHES; ++i) {
        int distance = note - cherry_branch_pitch(i);
        if (distance < 0) distance = -distance;
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    return best;
}

static void ui_discard_input(void)
{
    uint32_t ignored;
    plat_button_presses();
    plat_key_presses();
    for (int i = 0; i < NE; ++i)
        plat_enc(i);
    for (unsigned i = 0; i < 64u && plat_midi_in(&ignored); ++i) { }
}

static void ui_input_only(void)
{
    uint32_t pressed = plat_button_presses();
    if (pressed & (1u << B_FX)) {
        cherry_page = cherry_page == PAGE_FX ? PAGE_GARDEN : PAGE_FX;
        hint_label[0] = 0;
    } else if (pressed & (1u << B_GLO)) {
        cherry_page = cherry_page == PAGE_GLOBAL ? PAGE_GARDEN : PAGE_GLOBAL;
        hint_label[0] = 0;
    }
    cherry_adjust_controls();
    if (pressed & (1u << B_SEL))
        cherry_show_tuning();
    if (pressed & (1u << B_PLAY)) {
        cherry_params.running ^= 1u;
        cherry_audio_set(&cherry_params);
        ui_say("Rain", cherry_params.running ? "Playing" : "Paused");
    }
    if (pressed & (1u << B_HOME)) {
        cherry_page = PAGE_GARDEN;
        hint_label[0] = 0;
    } else if (pressed & (1u << B_ARP)) {
        if (cherry_patch_load()) {
            cherry_audio_set(&cherry_params);
            cherry_audio_set_voice(cherry_voice);
            cherry_apply_fx();
            cherry_apply_range();
            cherry_apply_noise();
            ui_say("Recall", "Blossom loaded");
        } else {
            ui_say("Recall", "No saved blossom");
        }
    } else if (pressed & (1u << B_SAVE)) {
        CherryPatch patch = {CHERRY_PATCH_MAGIC, 10u, cherry_params, cherry_voice, {0}, {0}, {0}, {0}};
        for (unsigned i = 0; i < FX_CONTROL_COUNT; ++i)
            patch.fx[i] = cherry_fx_values[i];
        for (unsigned i = 0; i < RANGE_CONTROLS; ++i)
            patch.range[i] = cherry_range[i];
        for (unsigned i = 0; i < NOISE_CONTROL_COUNT; ++i)
            patch.noise[i] = cherry_noise[i];
        int result = plat_store_save(OBJ_CHERRY, &patch, sizeof patch);
        ui_say("Save", result == 0 ? "Blossom saved" :
                       result == PLAT_STORE_OCCUPIED ? "Storage in use" : "Write failed");
    }
    uint32_t keys = plat_key_presses(), packet, branches = 0;
    for (unsigned i = 0; i < NKEYS; ++i)
        if ((keys >> i) & 1u)
            branches |= 1u << cherry_key_branch(i);
    for (unsigned i = 0; i < CHERRY_BRANCHES; ++i)
        if ((branches >> i) & 1u)
            cherry_audio_pluck((uint8_t)i, 100u);
    for (unsigned i = 0; i < 64u && plat_midi_in(&packet); ++i) {
        unsigned status = (packet >> 8) & 0xf0u, velocity = packet >> 24 & 0x7fu;
        if (status == 0x90u && velocity) {
            unsigned branch = cherry_midi_branch((int)(packet >> 16 & 0x7fu));
            if (branch < CHERRY_BRANCHES)
                cherry_audio_pluck((uint8_t)branch, (uint8_t)velocity);
        }
    }
}

static void cherry_leds(const CherrySnapshot *s)
{
    uint8_t levels[NKEYS];
    uint32_t held = plat_keys();
    for (unsigned i = 0; i < NKEYS; ++i) {
        unsigned branch = cherry_key_branch(i);
        uint32_t age = s->now_ms - s->hit_ms[branch];
        levels[i] = 0;
        if (s->hit_strength[branch] && age < 420u) {
            unsigned peak = 3u + s->hit_strength[branch] * 5u / 127u;
            levels[i] = (uint8_t)(1u + (peak - 1u) * (420u - age) / 420u);
        }
        if ((held >> i) & 1u)
            levels[i] = 8u;
    }
    uint32_t buttons = (uint32_t)cherry_params.running << B_PLAY | (uint32_t)(cherry_page == PAGE_FX) << B_FX |
                       (uint32_t)(cherry_page == PAGE_GLOBAL) << B_GLO;
    plat_led_levels(buttons, levels);
}

static void cherry_app_init(uint32_t seed)
{
    cherry_params = (CherryParams)CHERRY_DEFAULT_PARAMS;
    cherry_voice = cherry_fx_effect = 0;
    cherry_page = PAGE_GARDEN;
    for (unsigned i = 0; i < FX_CONTROL_COUNT; ++i)
        cherry_fx_values[i] = cherry_fx_defaults[i];
    for (unsigned i = 0; i < RANGE_CONTROLS; ++i)
        cherry_range[i] = cherry_range_defaults[i];
    for (unsigned i = 0; i < NOISE_CONTROL_COUNT; ++i)
        cherry_noise[i] = cherry_noise_defaults[i];
    cherry_patch_load();
    cherry_voice = CHERRY_STARTUP_VOICE;
    cherry_scene_init();
    cherry_audio_init(seed);
    cherry_audio_set(&cherry_params);
    cherry_audio_set_voice(cherry_voice);
    cherry_apply_fx();
    cherry_apply_range();
    cherry_apply_noise();
    plat_glow(0);
}

static void ui_frame(void)
{
    CherrySnapshot scene;
    cherry_audio_snapshot(&scene);
    cherry_leds(&scene);
    lcd_sync();
    for (unsigned i = 0; i < CHERRY_DROPS; ++i) {
        const CherryDrop *drop = &scene.drops[i];
        cherry_scene_set_drop(i, drop->branch, drop->start_ms, drop->impact_ms, drop->strength, drop->origin);
    }
    _Static_assert(CV_MAX >= 240u * 240u, "the garden needs a full LCD canvas");
    cherry_scene_draw(cv_px, scene.now_ms, scene.hit_ms, scene.hit_strength,
                      cherry_params.running ? cherry_params.rain : 0);
    cv_w = cv_h = 240u;
    cv_band(0, 240);
    int noise_page = cherry_page == PAGE_FX && cherry_fx_effect == EFFECT_NOISE;
    if (cherry_page != PAGE_GARDEN) {
        uint16_t selected = RGB(255, 189, 207), idle = RGB(170, 151, 166);
        cv_rect(4, 174, 232, 64, RGB(34, 20, 36));
        if (cherry_page == PAGE_FX) {
            static const char *const names[EFFECT_COUNT] = {"Echo", "Reverb", "Noise"};
            static const uint8_t tabs[EFFECT_COUNT] = {92, 141, 196};
            cv_text(9, 176, &FONT_S, "FX / Select", idle);
            for (unsigned i = 0; i < EFFECT_COUNT; ++i)
                cv_text(tabs[i], 176, &FONT_B, names[i], i == cherry_fx_effect ? selected : idle);
            cv_rect(tabs[cherry_fx_effect], 192, text_w(&FONT_B, names[cherry_fx_effect]), 2, selected);
        } else {
            cv_text(9, 176, &FONT_B, "Global", selected);
            const char *state = cherry_range[RANGE_LOW] == CHERRY_RANGE_AUTO ? "" : "Pitch range";
            if (cherry_branch_pitch(0) == CHERRY_RANGE_AUTO)
                state = "No scale notes";
            else if (!(cherry_range[RANGE_LOW_WEIGHT] || cherry_range[RANGE_HIGH_WEIGHT]))
                state = "Rain muted";
            cv_text(230 - text_w(&FONT_S, state), 176, &FONT_S, state, idle);
        }
        int divider = cherry_page == PAGE_FX ? 132 : 123;
        for (unsigned i = 0; i < 4u; ++i) {
            int left = i % 2 ? divider : 9, right = i % 2 ? 230 : divider - 9;
            int top = 197 + 20 * (int)(i / 2);
            char value[12];
            const char *label;
            if (noise_page) {
                static const char *const labels[] = {"Mix", "Tone", "Attack", "Decay"};
                label = labels[i];
                if (i == NOISE_ATTACK)
                    cherry_duration(value, cherry_audio_noise_attack_ms(cherry_noise[i]));
                else if (i == NOISE_DECAY)
                    cherry_duration(value, cherry_audio_noise_decay_ms(cherry_noise[i]));
                else
                    cherry_number(value, cherry_noise[i], "%");
            } else if (cherry_page == PAGE_FX) {
                label = cherry_fx_labels[cherry_fx_effect][i];
                cherry_fx_readout(value, cherry_fx_knobs[cherry_fx_effect][i]);
            } else {
                static const char *const labels[] = {"Lowest", "Highest", "Low Prob", "High Prob"};
                label = labels[i];
                cherry_range_readout(value, i);
            }
            cv_text(left, top, &FONT_S, label, RGB(255, 247, 238));
            cv_text(right - text_w(&FONT_B, value), top, &FONT_B, value, RGB(255, 189, 207));
        }
    }
    if (hint_label[0]) {
        if (plat_ms() - hint_started < 1500u) {
            int top = cherry_page == PAGE_GARDEN ? 218 : 151;
            cv_rect(4, top, 232, 21, RGB(34, 20, 36));
            cv_text(11, top + 2, &FONT_S, hint_label, RGB(255, 247, 238));
            cv_text(229 - text_w(&FONT_B, hint_value), top + 2, &FONT_B, hint_value, RGB(255, 189, 207));
        } else {
            hint_label[0] = 0;
        }
    }
    /* Each transfer matches the 57,600-byte physical LCD DMA used by the
     * board reference. The second transfer continues into the next poll. */
    lcd_blit(0, 0, 240, 120, cv_px);
    lcd_blit(0, 120, 240, 120, cv_px + 240u * 120u);
}
