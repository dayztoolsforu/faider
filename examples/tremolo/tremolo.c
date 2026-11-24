/*
 * A complete Faider extension in plain C: a tremolo (the level swung by a sine, RATE times a second,
 * DEPTH of the way down). Build it as a DLL and put it in %APPDATA%\Faider-next\Extensions; it shows
 * up as a section like Faider's own. See docs/SDK.md.
 *
 * This file is MIT-licensed, as is the header it's written against (sdk/include/faider/modifier.h).
 */

#include "faider/modifier.h"

#include <math.h>
#include <stdlib.h>

enum { RATE, DEPTH, PARAM_COUNT };

typedef struct {
    double rate;    /* sample rate */
    double phase;   /* 0..1 */
    float values[PARAM_COUNT];
} Tremolo;

static const faider_param_info params[PARAM_COUNT] = {
    /* id     name     unit   min    max     default flags */
    {RATE,  "Rate",  "Hz", 0.1f, 20.0f,  5.0f,  0},
    {DEPTH, "Depth", "%",  0.0f, 100.0f, 50.0f, 0},
};

/* Control thread: make an instance. Allocate everything here, never in process. */
static void* create(const faider_modifier_descriptor* descriptor, double sample_rate, uint32_t max_frames,
                    uint32_t num_channels) {
    Tremolo* t = (Tremolo*)calloc(1, sizeof(Tremolo));
    (void)descriptor;
    (void)max_frames;
    (void)num_channels;
    if (!t) return NULL;
    t->rate = sample_rate;
    t->values[RATE] = params[RATE].default_value;
    t->values[DEPTH] = params[DEPTH].default_value;
    return t;
}

static void destroy(void* self) { free(self); }
static void reset(void* self) { ((Tremolo*)self)->phase = 0.0; }

/* Audio thread: in place, real-time safe (no allocation, locks, I/O or waiting). */
static void process(void* self, float* const* channels, uint32_t num_channels, uint32_t num_frames) {
    Tremolo* t = (Tremolo*)self;
    const double step = t->values[RATE] / t->rate;
    const float depth = t->values[DEPTH] * 0.01f;
    uint32_t c, i;
    for (i = 0; i < num_frames; ++i) {
        /* 1 at the top of the swing, 1 - depth at the bottom */
        const float swing = (float)(0.5 + 0.5 * sin(6.283185307179586 * t->phase));
        const float gain = 1.0f - depth * (1.0f - swing);
        for (c = 0; c < num_channels; ++c) channels[c][i] *= gain;
        t->phase += step;
        if (t->phase >= 1.0) t->phase -= 1.0;
    }
}

static uint32_t latency_frames(const void* self) {
    (void)self;
    return 0; /* a tremolo doesn't delay the sound */
}

static uint32_t param_count(const void* self) {
    (void)self;
    return PARAM_COUNT;
}

static int param_info(const void* self, uint32_t index, faider_param_info* out) {
    (void)self;
    if (index >= PARAM_COUNT || !out) return 0;
    *out = params[index];
    return 1;
}

static float get_param(const void* self, uint32_t id) { return id < PARAM_COUNT ? ((const Tremolo*)self)->values[id] : 0.0f; }

/* Audio thread, between blocks. The host has already clamped the value to the range. */
static void set_param(void* self, uint32_t id, float value) {
    if (id < PARAM_COUNT) ((Tremolo*)self)->values[id] = value;
}

static const faider_modifier_vtable vtable = {
    sizeof(faider_modifier_vtable), create, destroy, reset, process, latency_frames,
    param_count, param_info, get_param, set_param,
    NULL, /* set_key: a tremolo takes no sidechain */
};

static const faider_modifier_descriptor tremolo = {
    FAIDER_MODIFIER_API_VERSION, sizeof(faider_modifier_descriptor),
    "com.example.tremolo", "Tremolo", "Example", "1.0.0", &vtable, NULL,
};

/* The entry point: Faider asks for 0, 1, 2... until it gets NULL. */
FAIDER_EXPORT const faider_modifier_descriptor* faider_get_modifier(uint32_t index) { return index == 0 ? &tremolo : NULL; }
