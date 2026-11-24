// LV2 plugins as Faider modifiers: the bundle's Turtle read with our own reader (Turtle.h), the
// plugin through the LV2 C API. Features offered: URID map and unmap, and isLive; a plugin that
// requires anything else is refused with what it wanted.

#include "faider/hosts/Catalog.h"

#include "../Library.h"
#include "Turtle.h"

#include "lv2/atom/atom.h"
#include "lv2/core/lv2.h"
#include "lv2/urid/urid.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

namespace faider::hosts {
namespace {

namespace fs = std::filesystem;
using turtle::Node;

const std::string kLv2 = "http://lv2plug.in/ns/lv2core#";
const std::string kRdfType = "http://www.w3.org/1999/02/22-rdf-syntax-ns#type";
const std::string kDoapName = "http://usefulinc.com/ns/doap#name";
const std::string kAtom = "http://lv2plug.in/ns/ext/atom#";

// ---- the bundle ----
struct Port {
    uint32_t index = 0;
    std::string symbol, name;
    bool input = false, audio = false, control = false, atom = false, cv = false, optional = false;
    bool toggled = false, integer = false, latency = false;
    float min = 0.0f, max = 1.0f, def = 0.0f;
};

struct Description {
    std::string uri, name, binary;
    std::vector<Port> ports;
    std::vector<std::string> required;  // feature URIs
};

float number(const std::optional<Node>& n, float fallback) {
    if (!n || n->kind != Node::Kind::Literal) return fallback;
    try {
        return std::stof(n->value);
    } catch (...) {
        return fallback;
    }
}

bool readBundle(const std::string& bundle, turtle::Store& store, std::string& error) {
    std::error_code ec;
    const fs::path dir = pathOf(bundle);
    if (!fs::is_directory(dir, ec)) {
        error = bundle + " isn't an LV2 bundle (a folder)";
        return false;
    }
    bool any = false;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.path().extension() != ".ttl") continue;
        std::ifstream in(entry.path(), std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        std::string why;
        if (!store.parse(text.str(), turtle::fileIriOf(utf8Of(entry.path())), why)) {
            error = utf8Of(entry.path().filename()) + ": " + why;
            return false;
        }
        any = true;
    }
    if (!any) error = bundle + " has no .ttl files";
    return any;
}

std::vector<Description> describe(const std::string& bundle, std::string& error) {
    std::vector<Description> out;
    turtle::Store store;
    if (!readBundle(bundle, store, error)) return out;
    for (const Node& plugin : store.subjects(kRdfType, turtle::iri(kLv2 + "Plugin"))) {
        Description d;
        d.uri = plugin.value;
        auto name = store.object(plugin, kDoapName);
        d.name = name ? name->value : plugin.value;
        auto binary = store.object(plugin, kLv2 + "binary");
        d.binary = binary ? turtle::pathOfFileIri(binary->value) : std::string();
        for (const Node& f : store.objects(plugin, kLv2 + "requiredFeature")) d.required.push_back(f.value);
        for (const Node& p : store.objects(plugin, kLv2 + "port")) {
            Port port;
            port.index = static_cast<uint32_t>(number(store.object(p, kLv2 + "index"), -1.0f));
            if (auto s = store.object(p, kLv2 + "symbol")) port.symbol = s->value;
            if (auto n = store.object(p, kLv2 + "name")) port.name = n->value;
            auto is = [&](const std::string& type) { return store.has(p, kRdfType, turtle::iri(type)); };
            port.input = is(kLv2 + "InputPort");
            port.audio = is(kLv2 + "AudioPort");
            port.control = is(kLv2 + "ControlPort");
            port.cv = is(kLv2 + "CVPort");
            port.atom = is(kAtom + "AtomPort");
            auto prop = [&](const std::string& what) { return store.has(p, kLv2 + "portProperty", turtle::iri(kLv2 + what)); };
            port.optional = prop("connectionOptional");
            port.toggled = prop("toggled");
            port.integer = prop("integer") || prop("enumeration");
            port.latency = prop("reportsLatency") || store.has(p, kLv2 + "designation", turtle::iri(kLv2 + "latency"));
            port.min = number(store.object(p, kLv2 + "minimum"), 0.0f);
            port.max = number(store.object(p, kLv2 + "maximum"), port.toggled ? 1.0f : std::max(1.0f, port.min));
            if (port.max < port.min) std::swap(port.min, port.max);
            port.def = std::clamp(number(store.object(p, kLv2 + "default"), port.min), port.min, port.max);
            if (port.toggled) {
                port.min = 0.0f;
                port.max = 1.0f;
                port.def = port.def >= 0.5f ? 1.0f : 0.0f;
            }
            d.ports.push_back(port);
        }
        std::sort(d.ports.begin(), d.ports.end(), [](const Port& a, const Port& b) { return a.index < b.index; });
        out.push_back(std::move(d));
    }
    if (out.empty() && error.empty()) error = bundle + " describes no plugins";
    return out;
}

// ---- features ----
struct Urids {
    std::mutex mutex;
    std::map<std::string, LV2_URID> ids;
    std::vector<std::string> uris{""};
};
Urids g_urids;

LV2_URID mapUri(LV2_URID_Map_Handle, const char* uri) {
    std::lock_guard<std::mutex> lock(g_urids.mutex);
    auto [it, added] = g_urids.ids.try_emplace(uri, static_cast<LV2_URID>(g_urids.uris.size()));
    if (added) g_urids.uris.push_back(uri);
    return it->second;
}
const char* unmapUri(LV2_URID_Unmap_Handle, LV2_URID urid) {
    std::lock_guard<std::mutex> lock(g_urids.mutex);
    return urid < g_urids.uris.size() ? g_urids.uris[urid].c_str() : nullptr;
}
LV2_URID_Map g_map{nullptr, mapUri};
LV2_URID_Unmap g_unmap{nullptr, unmapUri};
const LV2_Feature g_mapFeature{LV2_URID__map, &g_map};
const LV2_Feature g_unmapFeature{LV2_URID__unmap, &g_unmap};
const LV2_Feature g_liveFeature{LV2_CORE__isLive, nullptr};
const LV2_Feature* g_features[] = {&g_mapFeature, &g_unmapFeature, &g_liveFeature, nullptr};

bool supported(const std::string& feature) {
    return feature == LV2_URID__map || feature == LV2_URID__unmap || feature == LV2_CORE__isLive;
}

// ---- the binary ----
struct Lv2Tag {};
using DescriptorFn = const LV2_Descriptor* (*)(uint32_t);

const LV2_Descriptor* findDescriptor(Library& lib, const std::string& uri) {
    auto entry = lib.symbol<DescriptorFn>("lv2_descriptor");
    if (!entry) return nullptr;
    for (uint32_t i = 0;; ++i) {
        const LV2_Descriptor* d = entry(i);
        if (!d) return nullptr;
        if (uri == d->URI) return d;
    }
}

// ---- one instance ----
struct Instance {
    std::shared_ptr<Library> library;
    const LV2_Descriptor* descriptor = nullptr;
    LV2_Handle handle = nullptr;
    bool active = false;
    Description desc;
    std::vector<float> controls;  // one per port (control ports' memory)
    std::vector<uint32_t> audioIn, audioOut;
    uint32_t maxFrames = 0;
    std::vector<float> inData, outData, cvData;
    std::vector<std::vector<uint8_t>> atoms;
    int32_t latencyPort = -1;
    std::atomic<uint32_t> latency{0};

    std::vector<std::string> names;
    std::vector<faider_param_info> infos;  // id: the port index

    ~Instance() {
        if (handle) {
            if (active && descriptor->deactivate) descriptor->deactivate(handle);
            descriptor->cleanup(handle);
        }
    }
};

void* create(const faider_modifier_descriptor* d, double rate, uint32_t maxFrames, uint32_t) {
    const PluginInfo* info = infoOf(d);
    if (!info) return nullptr;
    std::string error;
    auto inst = std::make_unique<Instance>();
    for (auto& desc : describe(info->path, error))
        if (desc.uri == info->id) inst->desc = std::move(desc);
    if (inst->desc.uri.empty() || inst->desc.binary.empty()) return nullptr;
    for (const auto& f : inst->desc.required)
        if (!supported(f)) return nullptr;
    inst->library = loadLibrary<Lv2Tag>(inst->desc.binary, error, [](Library&, std::string&) { return true; });
    if (!inst->library) return nullptr;
    inst->descriptor = findDescriptor(*inst->library, info->id);
    if (!inst->descriptor) return nullptr;
    const std::string bundlePath = info->path + (info->path.back() == '\\' || info->path.back() == '/' ? "" : "\\");
    inst->handle = inst->descriptor->instantiate(inst->descriptor, rate, bundlePath.c_str(), g_features);
    if (!inst->handle) return nullptr;

    inst->maxFrames = maxFrames;
    const auto& ports = inst->desc.ports;
    uint32_t portCount = 0;
    for (const Port& p : ports) portCount = std::max(portCount, p.index + 1);
    inst->controls.assign(portCount, 0.0f);
    for (const Port& p : ports) {
        if (p.audio) (p.input ? inst->audioIn : inst->audioOut).push_back(p.index);
        if (p.control) inst->controls[p.index] = p.def;
    }
    if (inst->audioOut.empty()) return nullptr;
    inst->inData.assign(static_cast<size_t>(std::max<size_t>(1, inst->audioIn.size())) * maxFrames, 0.0f);
    inst->outData.assign(inst->audioOut.size() * maxFrames, 0.0f);
    inst->cvData.assign(maxFrames, 0.0f);

    // Every port connected: audio to our buffers, controls to their values, CV to silence, atom
    // ports to an empty sequence (inputs) or room for one (outputs).
    const LV2_URID sequence = mapUri(nullptr, LV2_ATOM__Sequence), chunk = mapUri(nullptr, LV2_ATOM__Chunk);
    for (const Port& p : ports) {
        void* where = nullptr;
        if (p.audio) {
            auto& list = p.input ? inst->audioIn : inst->audioOut;
            const size_t k = static_cast<size_t>(std::find(list.begin(), list.end(), p.index) - list.begin());
            where = (p.input ? inst->inData.data() : inst->outData.data()) + k * maxFrames;
        } else if (p.control) {
            where = &inst->controls[p.index];
        } else if (p.cv) {
            where = inst->cvData.data();
        } else if (p.atom) {
            inst->atoms.emplace_back(8192, uint8_t{0});
            auto* seq = reinterpret_cast<LV2_Atom_Sequence*>(inst->atoms.back().data());
            seq->atom.size = p.input ? sizeof(LV2_Atom_Sequence_Body) : static_cast<uint32_t>(8192 - sizeof(LV2_Atom));
            seq->atom.type = p.input ? sequence : chunk;
            where = seq;
        }
        inst->descriptor->connect_port(inst->handle, p.index, where);
    }
    for (const Port& p : ports)
        if (p.control && !p.input && p.latency) inst->latencyPort = static_cast<int32_t>(p.index);

    // Parameters: control inputs (settable), control outputs (read-only), by port index.
    for (const Port& p : ports) {
        if (!p.control || (!p.input && static_cast<int32_t>(p.index) == inst->latencyPort)) continue;
        inst->names.push_back(p.name.empty() ? p.symbol : p.name);
        const uint32_t flags = (p.input ? 0u : FAIDER_PARAM_OUTPUT) | (p.toggled ? FAIDER_PARAM_BOOLEAN : 0u) |
                               (p.integer && !p.toggled ? FAIDER_PARAM_STEPPED : 0u);
        inst->infos.push_back({p.index, nullptr, "", p.min, p.max, p.def, flags});
    }
    for (size_t i = 0; i < inst->infos.size(); ++i) inst->infos[i].name = inst->names[i].c_str();

    if (inst->descriptor->activate) inst->descriptor->activate(inst->handle);
    inst->active = true;
    return inst.release();
}

void destroy(void* self) { delete static_cast<Instance*>(self); }

void reset(void* self) {
    auto* inst = static_cast<Instance*>(self);
    if (inst->descriptor->deactivate) inst->descriptor->deactivate(inst->handle);
    if (inst->descriptor->activate) inst->descriptor->activate(inst->handle);
}

void process(void* self, float* const* ch, uint32_t channels, uint32_t frames) {
    auto* inst = static_cast<Instance*>(self);
    frames = std::min(frames, inst->maxFrames);
    const auto ins = static_cast<uint32_t>(inst->audioIn.size()), outs = static_cast<uint32_t>(inst->audioOut.size());
    for (uint32_t p = 0; p < ins; ++p)
        std::memcpy(inst->inData.data() + static_cast<size_t>(p) * inst->maxFrames, ch[std::min(p, channels - 1)], sizeof(float) * frames);
    inst->descriptor->run(inst->handle, frames);
    for (uint32_t c = 0; c < channels; ++c)
        std::memcpy(ch[c], inst->outData.data() + static_cast<size_t>(std::min(c, outs - 1)) * inst->maxFrames, sizeof(float) * frames);
    if (inst->latencyPort >= 0) inst->latency = static_cast<uint32_t>(std::max(0.0f, inst->controls[static_cast<size_t>(inst->latencyPort)]));
}

uint32_t latency(const void* self) { return static_cast<const Instance*>(self)->latency.load(); }
uint32_t paramCount(const void* self) { return static_cast<uint32_t>(static_cast<const Instance*>(self)->infos.size()); }
int paramInfo(const void* self, uint32_t index, faider_param_info* out) {
    const auto* inst = static_cast<const Instance*>(self);
    if (index >= inst->infos.size()) return 0;
    *out = inst->infos[index];
    return 1;
}
float getParam(const void* self, uint32_t id) {
    const auto* inst = static_cast<const Instance*>(self);
    return id < inst->controls.size() ? inst->controls[id] : 0.0f;
}
void setParam(void* self, uint32_t id, float value) {
    auto* inst = static_cast<Instance*>(self);
    if (id < inst->controls.size()) inst->controls[id] = value;  // (the port's own memory: read by the next run)
}

const faider_modifier_vtable kVtable = {sizeof(faider_modifier_vtable), create, destroy, reset, process, latency,
                                        paramCount, paramInfo, getParam, setParam, nullptr};

}  // namespace

const faider_modifier_vtable* lv2Vtable() { return &kVtable; }

std::vector<PluginInfo> scanLv2(const std::string& bundle, std::string& error) {
    std::vector<PluginInfo> out;
    for (const Description& d : describe(bundle, error)) {
        std::string missing;
        for (const auto& f : d.required)
            if (!supported(f)) missing += (missing.empty() ? "" : ", ") + f;
        if (!missing.empty()) {
            error = d.uri + " needs features Faider doesn't offer: " + missing;
            continue;
        }
        PluginInfo info;
        info.format = Format::Lv2;
        info.path = bundle;
        info.id = d.uri;
        info.name = d.name;
        for (const Port& p : d.ports)
            if (p.audio) ++(p.input ? info.inputs : info.outputs);
        out.push_back(std::move(info));
    }
    return out;
}

}  // namespace faider::hosts
