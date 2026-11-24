/*
 * Faider modifier API, version 1.
 *
 * A modifier is one processing unit in a channel's stack: a built-in section (gate, compressor,
 * EQ...), a hosted plugin, or a third-party extension. They all present this table, so the host
 * treats them the same way.
 *
 * This header is MIT-licensed (sdk/LICENSE) so extensions may use any licence.
 *
 * Threading contract (the host keeps it, a modifier may rely on it):
 *   - create / destroy / param_count / param_info run on the control thread.
 *   - process / reset / set_param / get_param run on the audio thread, never at the same time as
 *     each other. The host queues parameter changes and applies them between blocks.
 *   - latency_frames may be called from either thread, also while process runs: it must not block
 *     and should read only what set_param last wrote.
 *   - process must be real-time safe: no allocation, locks, I/O or waiting.
 *   - process is never given more than max_frames frames or a different channel count than create.
 *
 * An extension DLL exports FAIDER_ENTRY_POINT (faider_get_modifier_fn): called with 0, 1, 2... it
 * returns each modifier it offers, then NULL.
 */
#ifndef FAIDER_MODIFIER_H
#define FAIDER_MODIFIER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FAIDER_MODIFIER_API_VERSION 1u
#define FAIDER_ENTRY_POINT "faider_get_modifier"

#if defined(_WIN32)
#define FAIDER_EXPORT __declspec(dllexport)
#else
#define FAIDER_EXPORT __attribute__((visibility("default")))
#endif

/* faider_param_info.flags */
#define FAIDER_PARAM_BOOLEAN 1u  /* a switch: 0 or 1 */
#define FAIDER_PARAM_STEPPED 2u  /* whole numbers only (a choice) */
#define FAIDER_PARAM_OUTPUT  4u  /* read-only: the modifier reports it (gain reduction...); never set */

typedef struct faider_param_info {
    uint32_t id;           /* stable across versions of the modifier: sessions store it */
    const char* name;
    const char* unit;      /* "dB", "Hz", "ms", "%" or "" */
    float min_value;
    float max_value;
    float default_value;
    uint32_t flags;        /* FAIDER_PARAM_* */
} faider_param_info;

struct faider_modifier_descriptor;

typedef struct faider_modifier_vtable {
    uint32_t struct_size;  /* sizeof(faider_modifier_vtable) the modifier was built with */

    /* descriptor: the one this table was reached through (a host offering many plugins through one
       table tells them apart by its context). */
    void* (*create)(const struct faider_modifier_descriptor* descriptor, double sample_rate, uint32_t max_frames,
                    uint32_t num_channels);
    void (*destroy)(void* self);
    void (*reset)(void* self);
    /* In place: channels[c][f] for c < num_channels, f < num_frames. */
    void (*process)(void* self, float* const* channels, uint32_t num_channels, uint32_t num_frames);
    uint32_t (*latency_frames)(const void* self);

    uint32_t (*param_count)(const void* self);
    /* Returns 1 and fills *out for index < param_count, otherwise 0. */
    int (*param_info)(const void* self, uint32_t index, faider_param_info* out);
    float (*get_param)(const void* self, uint32_t id);
    /* The host clamps value to the parameter's range (and rounds a switch or a choice) before
       calling, and never sets a FAIDER_PARAM_OUTPUT parameter. */
    void (*set_param)(void* self, uint32_t id, float value);

    /* Optional (NULL: the modifier takes no key). The sidechain key for the next process call
       only: another signal for the modifier's detector. Called before every process call; key is
       NULL when there is none this block. The pointers stay valid until that process returns. */
    void (*set_key)(void* self, const float* const* key, uint32_t num_channels, uint32_t num_frames);
} faider_modifier_vtable;

typedef struct faider_modifier_descriptor {
    uint32_t api_version;  /* FAIDER_MODIFIER_API_VERSION */
    uint32_t struct_size;  /* sizeof(faider_modifier_descriptor) */
    const char* id;        /* reverse-DNS, unique and stable: "com.example.gate" */
    const char* name;
    const char* vendor;
    const char* version;
    const faider_modifier_vtable* vtable;
    void* context;         /* the provider's own data (NULL if it needs none); the host never reads it */
} faider_modifier_descriptor;

typedef const faider_modifier_descriptor* (*faider_get_modifier_fn)(uint32_t index);

#ifdef __cplusplus
}
#endif

#endif /* FAIDER_MODIFIER_H */
