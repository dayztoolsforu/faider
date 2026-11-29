#include "faider/hosts/Catalog.h"

#include <algorithm>

namespace faider::hosts {

const char* toString(Format format) {
    switch (format) {
        case Format::Clap: return "clap";
        case Format::Vst3: return "vst3";
        case Format::Lv2: return "lv2";
    }
    return "?";
}

std::vector<PluginInfo> scan(Format format, const std::string& path, std::string& error) {
    switch (format) {
        case Format::Clap: return scanClap(path, error);
        case Format::Vst3: return scanVst3(path, error);
        case Format::Lv2: return scanLv2(path, error);
    }
    return {};
}

struct Catalog::Entry {
    PluginInfo info;
    std::string modifierId;
    faider_modifier_descriptor descriptor{};
    bool retired = false;
    void point() {  // (the descriptor's strings are the entry's own)
        descriptor.id = modifierId.c_str();
        descriptor.name = info.name.c_str();
        descriptor.vendor = info.vendor.c_str();
        descriptor.version = info.version.c_str();
        descriptor.context = &info;
    }
};

Catalog::Catalog() = default;
Catalog::~Catalog() = default;

const faider_modifier_descriptor* Catalog::add(const PluginInfo& info) {
    const std::string id = std::string(toString(info.format)) + ":" + info.id;
    for (auto& e : entries_)
        if (e->modifierId == id) {
            e->info = info;  // (moved, or a new version: where it is now)
            e->retired = false;
            e->point();
            return &e->descriptor;
        }
    auto e = std::make_unique<Entry>();
    e->info = info;
    e->modifierId = id;
    const faider_modifier_vtable* vtable = info.format == Format::Clap ? clapVtable()
                                         : info.format == Format::Vst3 ? vst3Vtable()
                                                                       : lv2Vtable();
    e->descriptor = {FAIDER_MODIFIER_API_VERSION, sizeof(faider_modifier_descriptor), e->modifierId.c_str(), e->info.name.c_str(),
                     e->info.vendor.c_str(), e->info.version.c_str(), vtable, &e->info};
    entries_.push_back(std::move(e));
    return &entries_.back()->descriptor;
}

const faider_modifier_descriptor* Catalog::find(const std::string& modifierId) const {
    for (const auto& e : entries_)
        if (e->modifierId == modifierId && !e->retired) return &e->descriptor;
    return nullptr;
}

bool Catalog::retire(const std::string& modifierId) {
    for (auto& e : entries_)
        if (e->modifierId == modifierId && !e->retired) {
            e->retired = true;
            return true;
        }
    return false;
}

size_t Catalog::size() const { return all().size(); }

std::vector<const faider_modifier_descriptor*> Catalog::all() const {
    std::vector<const faider_modifier_descriptor*> out;
    for (const auto& e : entries_)
        if (!e->retired) out.push_back(&e->descriptor);
    return out;
}

const PluginInfo* infoOf(const faider_modifier_descriptor* descriptor) {
    if (!descriptor || !descriptor->context) return nullptr;
    const faider_modifier_vtable* v = descriptor->vtable;
    if (v != clapVtable() && v != vst3Vtable() && v != lv2Vtable()) return nullptr;
    return static_cast<const PluginInfo*>(descriptor->context);
}

}  // namespace faider::hosts
