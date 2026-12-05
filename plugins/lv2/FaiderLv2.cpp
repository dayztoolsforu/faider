// Faider's modifiers as LV2 plugins (urn:faider:<id>), stereo, their settable parameters as control
// ports, and latency reported. The bundle's .ttl is written by tools/faider-lv2-ttl from the same
// layout (Lv2Ports.h).

#include "Lv2Ports.h"

#include "lv2/core/lv2.h"
#include "lv2/state/state.h"
#include "lv2/urid/urid.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace {

using faider::modifiers::Modifier;
constexpr uint32_t kBlock = 4096;

struct Kind {
    const faider_modifier_descriptor* modifier;
    std::string uri;
    std::vector<faider_param_info> params;
    LV2_Descriptor lv2{};
};

std::vector<std::unique_ptr<Kind>>& kinds();

struct Plugin {
    const Kind* kind;
    std::unique_ptr<Modifier> modifier;
    const float* in[2]{};
    float* out[2]{};
    std::vector<const float*> controls;  // one per parameter
    std::vector<float> applied;
    float* latency = nullptr;
    LV2_URID stateKey = 0, chunk = 0;  // (0: the host offered no URID map, so no state)
};

LV2_Handle instantiate(const LV2_Descriptor* d, double rate, const char*, const LV2_Feature* const* features) {
    for (auto& k : kinds())
        if (&k->lv2 == d) {
            auto p = std::make_unique<Plugin>();
            p->kind = k.get();
            p->modifier = Modifier::create(k->modifier, rate, kBlock, 2);
            if (!p->modifier) return nullptr;
            p->controls.assign(k->params.size(), nullptr);
            p->applied.assign(k->params.size(), std::nanf(""));
            for (int i = 0; features && features[i]; ++i)
                if (!std::strcmp(features[i]->URI, LV2_URID__map)) {
                    auto* map = static_cast<LV2_URID_Map*>(features[i]->data);
                    p->stateKey = map->map(map->handle, "urn:faider:state:params");
                    p->chunk = map->map(map->handle, "http://lv2plug.in/ns/ext/atom#Chunk");
                }
            return p.release();
        }
    return nullptr;
}

void connect(LV2_Handle h, uint32_t port, void* data) {
    auto* p = static_cast<Plugin*>(h);
    if (port < 2) p->in[port] = static_cast<const float*>(data);
    else if (port < faider::lv2::kAudioPorts) p->out[port - 2] = static_cast<float*>(data);
    else if (port - faider::lv2::kAudioPorts < p->controls.size()) p->controls[port - faider::lv2::kAudioPorts] = static_cast<const float*>(data);
    else if (port == faider::lv2::kAudioPorts + p->controls.size()) p->latency = static_cast<float*>(data);
}

void activate(LV2_Handle h) { static_cast<Plugin*>(h)->modifier->reset(); }

void run(LV2_Handle h, uint32_t frames) {
    auto* p = static_cast<Plugin*>(h);
    for (size_t i = 0; i < p->controls.size(); ++i) {
        if (!p->controls[i] || *p->controls[i] == p->applied[i]) continue;
        p->applied[i] = *p->controls[i];
        p->modifier->setParam(p->kind->params[i].id, p->applied[i]);
    }
    if (!p->out[0] || !p->out[1]) return;
    for (int c = 0; c < 2; ++c) {
        if (p->in[c] && p->in[c] != p->out[c]) std::memcpy(p->out[c], p->in[c], sizeof(float) * frames);
        else if (!p->in[c]) std::memset(p->out[c], 0, sizeof(float) * frames);
    }
    for (uint32_t done = 0; done < frames; done += kBlock) {
        float* chunk[2] = {p->out[0] + done, p->out[1] + done};
        p->modifier->process(chunk, 2, std::min(kBlock, frames - done));
    }
    if (p->latency) *p->latency = static_cast<float>(p->modifier->latencyFrames());
}

void deactivate(LV2_Handle) {}
void cleanup(LV2_Handle h) { delete static_cast<Plugin*>(h); }
// State: the parameters as they were last applied (as the host's control ports had them).
LV2_State_Status save(LV2_Handle h, LV2_State_Store_Function store, LV2_State_Handle handle, uint32_t, const LV2_Feature* const*) {
    auto* p = static_cast<Plugin*>(h);
    if (!p->stateKey) return LV2_STATE_ERR_NO_FEATURE;
    std::vector<float> values(p->kind->params.size());
    for (size_t i = 0; i < values.size(); ++i) values[i] = p->modifier->param(p->kind->params[i].id);
    return store(handle, p->stateKey, values.data(), values.size() * sizeof(float), p->chunk, LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE);
}

LV2_State_Status restore(LV2_Handle h, LV2_State_Retrieve_Function retrieve, LV2_State_Handle handle, uint32_t, const LV2_Feature* const*) {
    auto* p = static_cast<Plugin*>(h);
    if (!p->stateKey) return LV2_STATE_ERR_NO_FEATURE;
    size_t size = 0;
    uint32_t type = 0, flags = 0;
    const auto* values = static_cast<const float*>(retrieve(handle, p->stateKey, &size, &type, &flags));
    if (!values || size != p->kind->params.size() * sizeof(float)) return LV2_STATE_ERR_BAD_TYPE;
    for (size_t i = 0; i < p->kind->params.size(); ++i) p->modifier->setParam(p->kind->params[i].id, values[i]);
    return LV2_STATE_SUCCESS;
}

const LV2_State_Interface kState = {save, restore};
const void* extensionData(const char* uri) { return !std::strcmp(uri, LV2_STATE__interface) ? &kState : nullptr; }

std::vector<std::unique_ptr<Kind>>& kinds() {
    static std::vector<std::unique_ptr<Kind>> list = [] {
        std::vector<std::unique_ptr<Kind>> out;
        for (const auto* d : faider::builtin::forPlugins()) {
            auto k = std::make_unique<Kind>();
            k->modifier = d;
            k->uri = faider::lv2::uriOf(d);
            k->params = faider::lv2::settableParams(d);
            k->lv2 = {k->uri.c_str(), instantiate, connect, activate, run, deactivate, cleanup, extensionData};
            out.push_back(std::move(k));
        }
        return out;
    }();
    return list;
}

}  // namespace

extern "C" LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor(uint32_t index) {
    return index < kinds().size() ? &kinds()[index]->lv2 : nullptr;
}
