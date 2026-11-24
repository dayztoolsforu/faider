// Faider's modifiers as LV2 plugins (urn:faider:<id>), stereo, their settable parameters as control
// ports, and latency reported. The bundle's .ttl is written by tools/faider-lv2-ttl from the same
// layout (Lv2Ports.h).

#include "Lv2Ports.h"

#include "lv2/core/lv2.h"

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
};

LV2_Handle instantiate(const LV2_Descriptor* d, double rate, const char*, const LV2_Feature* const*) {
    for (auto& k : kinds())
        if (&k->lv2 == d) {
            auto p = std::make_unique<Plugin>();
            p->kind = k.get();
            p->modifier = Modifier::create(k->modifier, rate, kBlock, 2);
            if (!p->modifier) return nullptr;
            p->controls.assign(k->params.size(), nullptr);
            p->applied.assign(k->params.size(), std::nanf(""));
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
const void* extensionData(const char*) { return nullptr; }

std::vector<std::unique_ptr<Kind>>& kinds() {
    static std::vector<std::unique_ptr<Kind>> list = [] {
        std::vector<std::unique_ptr<Kind>> out;
        for (const auto* d : faider::builtin::all()) {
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
