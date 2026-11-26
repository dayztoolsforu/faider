#include "faider/modifiers/Builtins.h"
#include "faider/Version.h"

#include <cmath>
#include <new>

namespace {

struct Gain {
    float db = 0.0f;
    float linear = 1.0f;
};

constexpr uint32_t kGainParam = 0;

void* create(const faider_modifier_descriptor*, double, uint32_t, uint32_t) { return new (std::nothrow) Gain{}; }
void destroy(void* self) { delete static_cast<Gain*>(self); }
void reset(void*) {}

void process(void* self, float* const* channels, uint32_t numChannels, uint32_t numFrames) {
    const float g = static_cast<Gain*>(self)->linear;
    for (uint32_t c = 0; c < numChannels; ++c)
        for (uint32_t f = 0; f < numFrames; ++f) channels[c][f] *= g;
}

uint32_t latencyFrames(const void*) { return 0; }
uint32_t paramCount(const void*) { return 1; }

int paramInfo(const void*, uint32_t index, faider_param_info* out) {
    if (index != 0 || !out) return 0;
    *out = {kGainParam, "Gain", "dB", -60.0f, 24.0f, 0.0f, 0};
    return 1;
}

float getParam(const void* self, uint32_t id) {
    return id == kGainParam ? static_cast<const Gain*>(self)->db : 0.0f;
}

void setParam(void* self, uint32_t id, float value) {
    if (id != kGainParam) return;
    auto* g = static_cast<Gain*>(self);
    g->db = value;
    g->linear = std::pow(10.0f, value / 20.0f);
}

const faider_modifier_vtable kVtable = {
    sizeof(faider_modifier_vtable), create, destroy, reset, process, latencyFrames,
    paramCount, paramInfo, getParam, setParam, nullptr,
};

const faider_modifier_descriptor kDescriptor = {
    FAIDER_MODIFIER_API_VERSION, sizeof(faider_modifier_descriptor),
    "dev.faider.gain", "Gain", "Faider", FAIDER_VERSION, &kVtable, nullptr,
};

}  // namespace

extern "C" const faider_modifier_descriptor* faider_builtin_gain(void) { return &kDescriptor; }
