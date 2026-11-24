// CLAP plugins as Faider modifiers.

#include "faider/hosts/Catalog.h"

#include "Library.h"

#include <clap/clap.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <vector>

namespace faider::hosts {
namespace {

struct ClapTag {};

struct ClapModule {
    std::shared_ptr<Library> library;
    const clap_plugin_entry_t* entry = nullptr;
    const clap_plugin_factory_t* factory = nullptr;
};

std::shared_ptr<ClapModule> loadClap(const std::string& path, std::string& error) {
    auto module = std::make_shared<ClapModule>();
    module->library = loadLibrary<ClapTag>(path, error, [&](Library& lib, std::string& why) {
        const auto* entry = lib.symbol<const clap_plugin_entry_t*>("clap_entry");
        if (!entry || !clap_version_is_compatible(entry->clap_version)) {
            why = path + " isn't a CLAP plugin this host understands";
            return false;
        }
        if (!entry->init(path.c_str())) {
            why = path + ": the plugin's init failed";
            return false;
        }
        lib.onUnload = [entry] { entry->deinit(); };
        return true;
    });
    if (!module->library) return nullptr;
    module->entry = module->library->symbol<const clap_plugin_entry_t*>("clap_entry");
    module->factory = static_cast<const clap_plugin_factory_t*>(module->entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    if (!module->factory) {
        error = path + " has no plugin factory";
        return nullptr;
    }
    return module;
}

// ---- the host side the plugin sees ----
const void* hostExtension(const clap_host_t*, const char*) { return nullptr; }
void hostNothing(const clap_host_t*) {}

// ---- one instance ----
struct Instance {
    std::shared_ptr<ClapModule> module;
    clap_host_t host{};
    const clap_plugin_t* plugin = nullptr;
    const clap_plugin_params_t* params = nullptr;
    const clap_plugin_latency_t* latencyExt = nullptr;
    const clap_plugin_state_t* state = nullptr;
    const clap_plugin_gui_t* gui = nullptr;
    bool guiCreated = false;
    uint32_t ourChannels = 2, pluginIn = 2, pluginOut = 2, maxFrames = 0;
    bool active = false, processing = false;
    int64_t steady = 0;
    std::atomic<uint32_t> latency{0};

    std::vector<std::string> names, units;
    std::vector<faider_param_info> infos;
    std::vector<float> values;

    // Parameter changes for the next block (set_param and process are both on the audio thread).
    std::array<clap_event_param_value_t, 512> pending{};
    uint32_t pendingCount = 0;

    std::vector<float> inData, outData;
    std::vector<float*> inPtrs, outPtrs;

    ~Instance() {
        if (plugin && guiCreated) gui->destroy(plugin);
        if (plugin) {
            if (processing) plugin->stop_processing(plugin);
            if (active) plugin->deactivate(plugin);
            plugin->destroy(plugin);
        }
    }
};

uint32_t eventsSize(const clap_input_events_t* list) { return static_cast<const Instance*>(list->ctx)->pendingCount; }
const clap_event_header_t* eventsGet(const clap_input_events_t* list, uint32_t index) {
    return &static_cast<const Instance*>(list->ctx)->pending[index].header;
}
bool eventsPush(const clap_output_events_t*, const clap_event_header_t*) { return true; }  // (gestures from its own UI: none yet)

uint32_t mainChannels(const clap_plugin_t* plugin, bool input, uint32_t fallback) {
    const auto* ports = static_cast<const clap_plugin_audio_ports_t*>(plugin->get_extension(plugin, CLAP_EXT_AUDIO_PORTS));
    if (!ports || ports->count(plugin, input) == 0) return input ? 0 : fallback;
    clap_audio_port_info_t info{};
    return ports->get(plugin, 0, input, &info) ? info.channel_count : fallback;
}

void* create(const faider_modifier_descriptor* d, double rate, uint32_t maxFrames, uint32_t channels) {
    const PluginInfo* info = infoOf(d);
    if (!info) return nullptr;
    std::string error;
    auto inst = std::make_unique<Instance>();
    inst->module = loadClap(info->path, error);
    if (!inst->module) return nullptr;
    inst->host = {CLAP_VERSION, inst.get(), "Faider", "Faider", "", "0.0.1", hostExtension, hostNothing, hostNothing, hostNothing};
    inst->plugin = inst->module->factory->create_plugin(inst->module->factory, &inst->host, info->id.c_str());
    if (!inst->plugin) return nullptr;
    if (!inst->plugin->init(inst->plugin)) {
        inst->plugin->destroy(inst->plugin);
        inst->plugin = nullptr;
        return nullptr;
    }
    inst->ourChannels = channels;
    inst->maxFrames = maxFrames;
    inst->pluginIn = mainChannels(inst->plugin, true, 0);
    inst->pluginOut = mainChannels(inst->plugin, false, 2);
    if (inst->pluginOut == 0) return nullptr;  // (destroyed by ~Instance)

    inst->params = static_cast<const clap_plugin_params_t*>(inst->plugin->get_extension(inst->plugin, CLAP_EXT_PARAMS));
    inst->latencyExt = static_cast<const clap_plugin_latency_t*>(inst->plugin->get_extension(inst->plugin, CLAP_EXT_LATENCY));
    inst->state = static_cast<const clap_plugin_state_t*>(inst->plugin->get_extension(inst->plugin, CLAP_EXT_STATE));
    inst->gui = static_cast<const clap_plugin_gui_t*>(inst->plugin->get_extension(inst->plugin, CLAP_EXT_GUI));
    if (inst->params) {
        const uint32_t n = inst->params->count(inst->plugin);
        inst->names.reserve(n);
        for (uint32_t i = 0; i < n; ++i) {
            clap_param_info_t p{};
            if (!inst->params->get_info(inst->plugin, i, &p)) continue;
            inst->names.emplace_back(p.name);
            double value = p.default_value;
            inst->params->get_value(inst->plugin, p.id, &value);
            const uint32_t flags = ((p.flags & CLAP_PARAM_IS_STEPPED) ? FAIDER_PARAM_STEPPED : 0u) |
                                   ((p.flags & CLAP_PARAM_IS_READONLY) ? FAIDER_PARAM_OUTPUT : 0u);
            const float lo = static_cast<float>(std::min(p.min_value, p.max_value)), hi = static_cast<float>(std::max(p.min_value, p.max_value));
            inst->infos.push_back({p.id, nullptr, "", lo, hi, std::clamp(static_cast<float>(p.default_value), lo, hi), flags});
            inst->values.push_back(std::clamp(static_cast<float>(value), lo, hi));
        }
        for (size_t i = 0; i < inst->infos.size(); ++i) inst->infos[i].name = inst->names[i].c_str();
    }

    if (!inst->plugin->activate(inst->plugin, rate, 1, maxFrames)) return nullptr;
    inst->active = true;
    inst->latency = inst->latencyExt ? inst->latencyExt->get(inst->plugin) : 0;
    inst->inData.assign(static_cast<size_t>(std::max(1u, inst->pluginIn)) * maxFrames, 0.0f);
    inst->outData.assign(static_cast<size_t>(inst->pluginOut) * maxFrames, 0.0f);
    for (uint32_t c = 0; c < std::max(1u, inst->pluginIn); ++c) inst->inPtrs.push_back(inst->inData.data() + static_cast<size_t>(c) * maxFrames);
    for (uint32_t c = 0; c < inst->pluginOut; ++c) inst->outPtrs.push_back(inst->outData.data() + static_cast<size_t>(c) * maxFrames);
    return inst.release();
}

void destroy(void* self) { delete static_cast<Instance*>(self); }

void reset(void* self) {
    auto* inst = static_cast<Instance*>(self);
    inst->plugin->reset(inst->plugin);
}

void process(void* self, float* const* ch, uint32_t channels, uint32_t frames) {
    auto* inst = static_cast<Instance*>(self);
    if (!inst->processing) inst->processing = inst->plugin->start_processing(inst->plugin);
    frames = std::min(frames, inst->maxFrames);
    // Our channels onto the plugin's: each of its inputs takes ours (the last again if it has more);
    // each of ours takes its outputs the same way.
    for (uint32_t p = 0; p < inst->pluginIn; ++p) std::memcpy(inst->inPtrs[p], ch[std::min(p, channels - 1)], sizeof(float) * frames);

    clap_audio_buffer_t in{inst->inPtrs.data(), nullptr, inst->pluginIn, 0, 0};
    clap_audio_buffer_t out{inst->outPtrs.data(), nullptr, inst->pluginOut, 0, 0};
    clap_input_events_t events{inst, eventsSize, eventsGet};
    clap_output_events_t outEvents{inst, eventsPush};
    clap_process_t p{inst->steady, frames, nullptr, &in, &out, inst->pluginIn ? 1u : 0u, 1u, &events, &outEvents};
    const clap_process_status status = inst->processing ? inst->plugin->process(inst->plugin, &p) : CLAP_PROCESS_ERROR;
    inst->pendingCount = 0;
    inst->steady += frames;
    if (status == CLAP_PROCESS_ERROR) return;  // (the sound passes as it came)
    for (uint32_t c = 0; c < channels; ++c) std::memcpy(ch[c], inst->outPtrs[std::min(c, inst->pluginOut - 1)], sizeof(float) * frames);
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
    for (size_t i = 0; i < inst->infos.size(); ++i)
        if (inst->infos[i].id == id) return inst->values[i];
    return 0.0f;
}
void setParam(void* self, uint32_t id, float value) {
    auto* inst = static_cast<Instance*>(self);
    for (size_t i = 0; i < inst->infos.size(); ++i) {
        if (inst->infos[i].id != id) continue;
        inst->values[i] = value;
        // A second change to the same parameter before the block replaces the first.
        for (uint32_t k = 0; k < inst->pendingCount; ++k)
            if (inst->pending[k].param_id == id) {
                inst->pending[k].value = value;
                return;
            }
        if (inst->pendingCount == inst->pending.size()) return;
        clap_event_param_value_t& e = inst->pending[inst->pendingCount++];
        e = {};
        e.header = {sizeof(clap_event_param_value_t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
        e.param_id = id;
        e.note_id = e.port_index = e.channel = e.key = -1;
        e.value = value;
        return;
    }
}

// ---- state, text, editor ----
int saveState(const void* self, void (*write)(void*, const void*, uint32_t), void* ctx) {
    const auto* inst = static_cast<const Instance*>(self);
    if (!inst->state) return 0;
    struct Out {
        void (*write)(void*, const void*, uint32_t);
        void* ctx;
    } out{write, ctx};
    clap_ostream_t stream{&out, [](const clap_ostream_t* s, const void* buffer, uint64_t size) -> int64_t {
                              auto* o = static_cast<Out*>(s->ctx);
                              o->write(o->ctx, buffer, static_cast<uint32_t>(size));
                              return static_cast<int64_t>(size);
                          }};
    return inst->state->save(inst->plugin, &stream) ? 1 : 0;
}

int loadState(void* self, const void* data, uint32_t size) {
    auto* inst = static_cast<Instance*>(self);
    if (!inst->state) return 0;
    struct In {
        const uint8_t* data;
        uint64_t size, at;
    } in{static_cast<const uint8_t*>(data), size, 0};
    clap_istream_t stream{&in, [](const clap_istream_t* s, void* buffer, uint64_t size) -> int64_t {
                              auto* i = static_cast<In*>(s->ctx);
                              const uint64_t n = std::min(size, i->size - i->at);
                              if (n) std::memcpy(buffer, i->data + i->at, static_cast<size_t>(n));
                              i->at += n;
                              return static_cast<int64_t>(n);
                          }};
    if (!inst->state->load(inst->plugin, &stream)) return 0;
    // Its parameters may have changed with it.
    if (inst->params)
        for (size_t i = 0; i < inst->infos.size(); ++i) {
            double v = inst->values[i];
            if (inst->params->get_value(inst->plugin, inst->infos[i].id, &v))
                inst->values[i] = std::clamp(static_cast<float>(v), inst->infos[i].min_value, inst->infos[i].max_value);
        }
    if (inst->latencyExt) inst->latency = inst->latencyExt->get(inst->plugin);
    return 1;
}

int paramText(const void* self, uint32_t id, float value, char* out, uint32_t size) {
    const auto* inst = static_cast<const Instance*>(self);
    return inst->params && inst->params->value_to_text && inst->params->value_to_text(inst->plugin, id, value, out, size) ? 1 : 0;
}

int editorOpen(void* self, void* parent, uint32_t* width, uint32_t* height) {
    auto* inst = static_cast<Instance*>(self);
    const clap_plugin_gui_t* gui = inst->gui;
    if (!gui || !gui->is_api_supported(inst->plugin, CLAP_WINDOW_API_WIN32, false)) return 0;
    if (!gui->create(inst->plugin, CLAP_WINDOW_API_WIN32, false)) return 0;
    inst->guiCreated = true;
    clap_window_t window{};
    window.api = CLAP_WINDOW_API_WIN32;
    window.win32 = parent;
    if (!gui->set_parent(inst->plugin, &window) || !gui->get_size(inst->plugin, width, height)) {
        gui->destroy(inst->plugin);
        inst->guiCreated = false;
        return 0;
    }
    gui->show(inst->plugin);
    return 1;
}

void editorClose(void* self) {
    auto* inst = static_cast<Instance*>(self);
    if (!inst->guiCreated) return;
    inst->gui->hide(inst->plugin);
    inst->gui->destroy(inst->plugin);
    inst->guiCreated = false;
}

const faider_modifier_vtable kVtable = {sizeof(faider_modifier_vtable), create, destroy, reset, process, latency,
                                        paramCount, paramInfo, getParam, setParam, nullptr,
                                        saveState, loadState, paramText, editorOpen, editorClose};

}  // namespace

const faider_modifier_vtable* clapVtable() { return &kVtable; }

std::vector<PluginInfo> scanClap(const std::string& path, std::string& error) {
    std::vector<PluginInfo> out;
    auto module = loadClap(path, error);
    if (!module) return out;
    const uint32_t n = module->factory->get_plugin_count(module->factory);
    for (uint32_t i = 0; i < n; ++i) {
        const clap_plugin_descriptor_t* d = module->factory->get_plugin_descriptor(module->factory, i);
        if (!d || !d->id) continue;
        PluginInfo info;
        info.format = Format::Clap;
        info.path = path;
        info.id = d->id;
        info.name = d->name ? d->name : d->id;
        info.vendor = d->vendor ? d->vendor : "";
        info.version = d->version ? d->version : "";
        // The channel counts need an instance.
        clap_host_t host{CLAP_VERSION, nullptr, "Faider", "Faider", "", "0.0.1", hostExtension, hostNothing, hostNothing, hostNothing};
        if (const clap_plugin_t* plugin = module->factory->create_plugin(module->factory, &host, d->id)) {
            if (plugin->init(plugin)) {
                info.inputs = mainChannels(plugin, true, 0);
                info.outputs = mainChannels(plugin, false, 0);
            }
            plugin->destroy(plugin);
        }
        out.push_back(std::move(info));
    }
    return out;
}

}  // namespace faider::hosts
