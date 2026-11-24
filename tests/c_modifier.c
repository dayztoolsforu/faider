/* A modifier written in plain C against sdk/include/faider/modifier.h, as an extension author
   would: it proves the header compiles as C and that the host runs a C modifier. It adds 1.0 to
   every sample and reports 32 frames of latency. */

#include "faider/modifier.h"

#include <stdlib.h>

typedef struct { float offset; } AddOne;

static void* create(const faider_modifier_descriptor* descriptor, double sample_rate, uint32_t max_frames,
                    uint32_t num_channels) {
    AddOne* self;
    (void)descriptor;
    (void)sample_rate; (void)max_frames; (void)num_channels;
    self = (AddOne*)malloc(sizeof(AddOne));
    if (self) self->offset = 1.0f;
    return self;
}
static void destroy(void* self) { free(self); }
static void reset(void* self) { (void)self; }
static void process(void* self, float* const* channels, uint32_t num_channels, uint32_t num_frames) {
    uint32_t c, f;
    const float offset = ((AddOne*)self)->offset;
    for (c = 0; c < num_channels; ++c)
        for (f = 0; f < num_frames; ++f) channels[c][f] += offset;
}
static uint32_t latency_frames(const void* self) { (void)self; return 32; }
static uint32_t param_count(const void* self) { (void)self; return 0; }
static int param_info(const void* self, uint32_t index, faider_param_info* out) {
    (void)self; (void)index; (void)out;
    return 0;
}
static float get_param(const void* self, uint32_t id) { (void)self; (void)id; return 0.0f; }
static void set_param(void* self, uint32_t id, float value) { (void)self; (void)id; (void)value; }

static const faider_modifier_vtable vtable = {
    sizeof(faider_modifier_vtable), create, destroy, reset, process, latency_frames,
    param_count, param_info, get_param, set_param, NULL,
};

static const faider_modifier_descriptor descriptor = {
    FAIDER_MODIFIER_API_VERSION, sizeof(faider_modifier_descriptor),
    "test.c.add-one", "Add one", "Test", "1.0.0", &vtable, NULL,
};

const faider_modifier_descriptor* test_c_modifier(void) { return &descriptor; }
