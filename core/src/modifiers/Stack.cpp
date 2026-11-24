#include "faider/modifiers/Stack.h"

#include <algorithm>
#include <cmath>

namespace faider::modifiers {

const char* toString(LoadError error) {
    switch (error) {
        case LoadError::None: return "loaded";
        case LoadError::Null: return "no descriptor";
        case LoadError::ApiVersion: return "made for another version of the modifier API";
        case LoadError::StructSize: return "descriptor or table is too small";
        case LoadError::MissingFunction: return "a required function is missing";
        case LoadError::EmptyId: return "the modifier has no id";
        case LoadError::BadFormat: return "channel count or block size not supported";
        case LoadError::CreateFailed: return "the modifier failed to start";
    }
    return "?";
}

LoadError checkDescriptor(const faider_modifier_descriptor* d) {
    if (!d) return LoadError::Null;
    if (d->api_version != FAIDER_MODIFIER_API_VERSION) return LoadError::ApiVersion;
    if (d->struct_size < sizeof(faider_modifier_descriptor)) return LoadError::StructSize;
    if (!d->id || !*d->id) return LoadError::EmptyId;
    const faider_modifier_vtable* v = d->vtable;
    if (!v) return LoadError::MissingFunction;
    if (v->struct_size < sizeof(faider_modifier_vtable)) return LoadError::StructSize;
    if (!v->create || !v->destroy || !v->reset || !v->process || !v->latency_frames || !v->param_count ||
        !v->param_info || !v->get_param || !v->set_param)
        return LoadError::MissingFunction;
    return LoadError::None;
}

std::unique_ptr<Modifier> Modifier::create(const faider_modifier_descriptor* d, double sampleRate,
                                           uint32_t maxFrames, uint32_t channels, LoadError* error) {
    auto fail = [error](LoadError e) {
        if (error) *error = e;
        return std::unique_ptr<Modifier>{};
    };
    if (LoadError e = checkDescriptor(d); e != LoadError::None) return fail(e);
    if (channels < 1 || channels > kMaxChannels || maxFrames == 0 || !(sampleRate > 0.0))
        return fail(LoadError::BadFormat);
    void* self = d->vtable->create(sampleRate, maxFrames, channels);
    if (!self) return fail(LoadError::CreateFailed);
    if (error) *error = LoadError::None;
    return std::unique_ptr<Modifier>(new Modifier(d, self));
}

Modifier::~Modifier() { vtable_->destroy(self_); }

bool Modifier::paramInfo(uint32_t index, faider_param_info& out) const {
    return vtable_->param_info(self_, index, &out) != 0;
}

bool Modifier::setParam(uint32_t id, float value) {
    if (std::isnan(value)) return false;
    const uint32_t count = paramCount();
    for (uint32_t i = 0; i < count; ++i) {
        faider_param_info info{};
        if (!paramInfo(i, info) || info.id != id) continue;
        vtable_->set_param(self_, id, std::clamp(value, info.min_value, info.max_value));
        return true;
    }
    return false;
}

LoadError Stack::insert(size_t position, const faider_modifier_descriptor* descriptor) {
    if (position > modifiers_.size()) position = modifiers_.size();
    LoadError error = LoadError::None;
    auto modifier = Modifier::create(descriptor, sampleRate_, maxFrames_, channels_, &error);
    if (!modifier) return error;
    modifiers_.insert(modifiers_.begin() + static_cast<std::ptrdiff_t>(position), std::move(modifier));
    return LoadError::None;
}

bool Stack::remove(size_t position) {
    if (position >= modifiers_.size()) return false;
    modifiers_.erase(modifiers_.begin() + static_cast<std::ptrdiff_t>(position));
    return true;
}

bool Stack::move(size_t from, size_t to) {
    if (from >= modifiers_.size() || to >= modifiers_.size()) return false;
    auto moving = std::move(modifiers_[from]);
    modifiers_.erase(modifiers_.begin() + static_cast<std::ptrdiff_t>(from));
    modifiers_.insert(modifiers_.begin() + static_cast<std::ptrdiff_t>(to), std::move(moving));
    return true;
}

bool Stack::setBypassed(size_t position, bool bypassed) {
    if (position >= modifiers_.size()) return false;
    modifiers_[position]->bypassed = bypassed;
    return true;
}

void Stack::process(float* const* channels, uint32_t numFrames) {
    float* chunk[kMaxChannels]{};
    for (uint32_t offset = 0; offset < numFrames; offset += maxFrames_) {
        const uint32_t frames = std::min(maxFrames_, numFrames - offset);
        for (uint32_t c = 0; c < channels_; ++c) chunk[c] = channels[c] + offset;
        for (auto& m : modifiers_)
            if (!m->bypassed) m->process(chunk, channels_, frames);
    }
}

uint32_t Stack::latencyFrames() const {
    uint32_t total = 0;
    for (const auto& m : modifiers_)
        if (!m->bypassed) total += m->latencyFrames();
    return total;
}

}  // namespace faider::modifiers
