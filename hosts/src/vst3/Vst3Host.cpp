// VST3 plugins as Faider modifiers, from the VST3 interfaces alone (pluginterfaces, MIT).

#include "faider/hosts/Catalog.h"

#include "../Library.h"
#include "Vst3Support.h"

#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/base/smartpointer.h"
#include "pluginterfaces/vst/ivstattributes.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivsthostapplication.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/vstspeaker.h"

#include <filesystem>
#include <map>
#include <variant>

namespace faider::hosts {
namespace {

using namespace Steinberg;
using namespace faider::vst3;

// ---- what the plugin may ask the host to make ----
class Attributes : public Vst::IAttributeList {
public:
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IAttributeList)
        QUERY_INTERFACE(queried, obj, Vst::IAttributeList::iid, Vst::IAttributeList)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return ++refs_; }
    uint32 PLUGIN_API release() override {
        const uint32 r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    tresult PLUGIN_API setInt(AttrID id, int64 v) override { return set(id, v); }
    tresult PLUGIN_API getInt(AttrID id, int64& v) override { return get(id, v); }
    tresult PLUGIN_API setFloat(AttrID id, double v) override { return set(id, v); }
    tresult PLUGIN_API getFloat(AttrID id, double& v) override { return get(id, v); }
    tresult PLUGIN_API setString(AttrID id, const Vst::TChar* s) override {
        std::u16string v;
        for (; s && *s; ++s) v += static_cast<char16_t>(*s);
        return set(id, v);
    }
    tresult PLUGIN_API getString(AttrID id, Vst::TChar* out, uint32 bytes) override {
        std::u16string v;
        if (get(id, v) != kResultOk) return kResultFalse;
        const size_t n = std::min<size_t>(v.size(), bytes / sizeof(Vst::TChar) - 1);
        for (size_t i = 0; i < n; ++i) out[i] = static_cast<Vst::TChar>(v[i]);
        out[n] = 0;
        return kResultOk;
    }
    tresult PLUGIN_API setBinary(AttrID id, const void* data, uint32 bytes) override {
        const auto* b = static_cast<const char*>(data);
        return set(id, std::vector<char>(b, b + bytes));
    }
    tresult PLUGIN_API getBinary(AttrID id, const void*& data, uint32& bytes) override {
        auto it = values_.find(id);
        if (it == values_.end() || !std::holds_alternative<std::vector<char>>(it->second)) return kResultFalse;
        const auto& v = std::get<std::vector<char>>(it->second);
        data = v.data();
        bytes = static_cast<uint32>(v.size());
        return kResultOk;
    }

private:
    using Value = std::variant<int64, double, std::u16string, std::vector<char>>;
    template <class T>
    tresult set(AttrID id, T v) {
        if (!id) return kInvalidArgument;
        values_[id] = std::move(v);
        return kResultOk;
    }
    template <class T>
    tresult get(AttrID id, T& v) {
        auto it = values_.find(id ? id : "");
        if (it == values_.end() || !std::holds_alternative<T>(it->second)) return kResultFalse;
        v = std::get<T>(it->second);
        return kResultOk;
    }
    std::map<std::string, Value> values_;
    std::atomic<uint32> refs_{1};
};

class Message : public Vst::IMessage {
public:
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IMessage)
        QUERY_INTERFACE(queried, obj, Vst::IMessage::iid, Vst::IMessage)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return ++refs_; }
    uint32 PLUGIN_API release() override {
        const uint32 r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    FIDString PLUGIN_API getMessageID() override { return id_.c_str(); }
    void PLUGIN_API setMessageID(FIDString id) override { id_ = id ? id : ""; }
    Vst::IAttributeList* PLUGIN_API getAttributes() override { return attributes_; }
    ~Message() { attributes_->release(); }

private:
    std::string id_;
    Attributes* attributes_ = new Attributes;
    std::atomic<uint32> refs_{1};
};

class HostApplication : public Vst::IHostApplication {
public:
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IHostApplication)
        QUERY_INTERFACE(queried, obj, Vst::IHostApplication::iid, Vst::IHostApplication)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }  // one for the whole program
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API getName(Vst::String128 name) override {
        utf16("Faider", name, 128);
        return kResultOk;
    }
    tresult PLUGIN_API createInstance(TUID cid, TUID wanted, void** obj) override {
        if (FUnknownPrivate::iidEqual(cid, Vst::IMessage::iid) && FUnknownPrivate::iidEqual(wanted, Vst::IMessage::iid)) {
            *obj = static_cast<Vst::IMessage*>(new Message);
            return kResultOk;
        }
        if (FUnknownPrivate::iidEqual(cid, Vst::IAttributeList::iid) && FUnknownPrivate::iidEqual(wanted, Vst::IAttributeList::iid)) {
            *obj = static_cast<Vst::IAttributeList*>(new Attributes);
            return kResultOk;
        }
        *obj = nullptr;
        return kResultFalse;
    }
};
HostApplication g_host;

// ---- a module ----
struct Vst3Tag {};
using InitModule = bool(PLUGIN_API*)();
using GetFactory = IPluginFactory*(PLUGIN_API*)();

struct Vst3Module {
    std::shared_ptr<Library> library;
    IPluginFactory* factory = nullptr;  // this module's own reference, let go before the library
    ~Vst3Module() {
        if (factory) factory->release();
    }
};

std::string binaryOf(const std::string& path) {
    namespace fs = std::filesystem;
    const fs::path p = pathOf(path);
    std::error_code ec;
    if (fs::is_directory(p, ec)) return utf8Of(p / "Contents" / "x86_64-win" / p.filename());
    return path;
}

std::shared_ptr<Vst3Module> loadVst3(const std::string& path, std::string& error) {
    auto module = std::make_shared<Vst3Module>();
    const std::string binary = binaryOf(path);
    IPluginFactory* factory = nullptr;
    module->library = loadLibrary<Vst3Tag>(binary, error, [&](Library& lib, std::string& why) {
        if (auto init = lib.symbol<InitModule>("InitDll"); init && !init()) {
            why = path + ": the plugin's InitDll failed";
            return false;
        }
        auto get = lib.symbol<GetFactory>("GetPluginFactory");
        IPluginFactory* f = get ? get() : nullptr;
        if (!f) {
            why = path + " isn't a VST3 plugin (no factory)";
            return false;
        }
        IPluginFactory3* f3 = nullptr;
        if (f->queryInterface(IPluginFactory3::iid, reinterpret_cast<void**>(&f3)) == kResultOk && f3) {
            f3->setHostContext(&g_host);
            f3->release();
        }
        auto exit = lib.symbol<InitModule>("ExitDll");
        lib.onUnload = [f, exit] {
            f->release();
            if (exit) exit();
        };
        return true;
    });
    if (!module->library) return nullptr;
    // The factory is fetched again (cheap, refcounted) so this module holds its own reference.
    auto get = module->library->symbol<GetFactory>("GetPluginFactory");
    factory = get ? get() : nullptr;
    if (!factory) {
        error = path + ": no factory";
        return nullptr;
    }
    module->factory = factory;
    return module;
}

std::string hexOf(const TUID cid) {
    static const char* digits = "0123456789ABCDEF";
    std::string s;
    for (int i = 0; i < 16; ++i) {
        const auto b = static_cast<uint8_t>(cid[i]);
        s += digits[b >> 4];
        s += digits[b & 15];
    }
    return s;
}

bool cidOf(const std::string& hex, TUID out) {
    if (hex.size() != 32) return false;
    for (int i = 0; i < 16; ++i) out[i] = static_cast<char>(std::stoi(hex.substr(static_cast<size_t>(2 * i), 2), nullptr, 16));
    return true;
}

// ---- one instance ----
struct Instance;

class Handler : public Vst::IComponentHandler {
public:
    explicit Handler(Instance* owner) : owner_(owner) {}
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IComponentHandler)
        QUERY_INTERFACE(queried, obj, Vst::IComponentHandler::iid, Vst::IComponentHandler)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }  // (owned by its Instance)
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API beginEdit(Vst::ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(Vst::ParamID, Vst::ParamValue) override { return kResultOk; }  // (its own UI: none yet)
    tresult PLUGIN_API endEdit(Vst::ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32 flags) override;

private:
    Instance* owner_;
};

struct Instance {
    std::shared_ptr<Vst3Module> module;
    Vst::IComponent* component = nullptr;
    Vst::IAudioProcessor* processor = nullptr;
    Vst::IEditController* controller = nullptr;
    bool separateController = false, connected = false, active = false, processing = false;
    Handler handler{this};
    std::atomic<uint32_t> latency{0};

    uint32_t ourChannels = 2, pluginIn = 0, pluginOut = 0, maxFrames = 0;
    std::vector<float> inData, outData;
    std::vector<float*> inPtrs, outPtrs;

    std::vector<std::string> names;
    std::vector<faider_param_info> infos;
    std::vector<float> values;
    ParamChanges changes;

    ~Instance() {
        if (processor && processing) processor->setProcessing(false);
        if (component && active) component->setActive(false);
        if (connected) {
            FUnknownPtr<Vst::IConnectionPoint> a(component), b(controller);
            if (a && b) {
                a->disconnect(b);
                b->disconnect(a);
            }
        }
        if (controller) {
            controller->setComponentHandler(nullptr);
            if (separateController) controller->terminate();
            controller->release();
        }
        if (processor) processor->release();
        if (component) {
            component->terminate();
            component->release();
        }
    }
};

tresult PLUGIN_API Handler::restartComponent(int32 flags) {
    if ((flags & Vst::kLatencyChanged) && owner_->processor) owner_->latency = owner_->processor->getLatencySamples();
    return kResultOk;
}

uint32_t busChannels(Vst::IComponent* c, Vst::BusDirection dir) {
    if (c->getBusCount(Vst::kAudio, dir) < 1) return 0;
    Vst::BusInfo info{};
    return c->getBusInfo(Vst::kAudio, dir, 0, info) == kResultOk ? static_cast<uint32_t>(info.channelCount) : 0;
}

void* create(const faider_modifier_descriptor* d, double rate, uint32_t maxFrames, uint32_t channels) {
    const PluginInfo* info = infoOf(d);
    TUID cid{};
    if (!info || !cidOf(info->id, cid)) return nullptr;
    std::string error;
    auto inst = std::make_unique<Instance>();
    inst->module = loadVst3(info->path, error);
    if (!inst->module) return nullptr;
    IPluginFactory* factory = inst->module->factory;
    if (factory->createInstance(cid, Vst::IComponent::iid, reinterpret_cast<void**>(&inst->component)) != kResultOk || !inst->component)
        return nullptr;
    if (inst->component->initialize(&g_host) != kResultOk) {
        inst->component->release();
        inst->component = nullptr;
        return nullptr;
    }
    if (inst->component->queryInterface(Vst::IAudioProcessor::iid, reinterpret_cast<void**>(&inst->processor)) != kResultOk)
        return nullptr;

    // The controller: the component itself, or a separate class connected to it.
    if (inst->component->queryInterface(Vst::IEditController::iid, reinterpret_cast<void**>(&inst->controller)) != kResultOk) {
        inst->controller = nullptr;
        TUID controllerId{};
        if (inst->component->getControllerClassId(controllerId) == kResultOk &&
            factory->createInstance(controllerId, Vst::IEditController::iid, reinterpret_cast<void**>(&inst->controller)) == kResultOk &&
            inst->controller) {
            inst->separateController = true;
            inst->controller->initialize(&g_host);
            FUnknownPtr<Vst::IConnectionPoint> a(inst->component), b(inst->controller);
            if (a && b) {
                a->connect(b);
                b->connect(a);
                inst->connected = true;
            }
        }
    }
    if (inst->controller) {
        inst->controller->setComponentHandler(&inst->handler);
        auto* stream = new MemoryStream;
        if (inst->component->getState(stream) == kResultOk) {
            stream->seek(0, IBStream::kIBSeekSet, nullptr);
            inst->controller->setComponentState(stream);
        }
        stream->release();
    }

    // Buses: the main ones stereo (or what the plugin insists on), the rest left off.
    const int32 ins = inst->component->getBusCount(Vst::kAudio, Vst::kInput);
    const int32 outs = inst->component->getBusCount(Vst::kAudio, Vst::kOutput);
    if (outs < 1) return nullptr;
    std::vector<Vst::SpeakerArrangement> inArr(static_cast<size_t>(ins)), outArr(static_cast<size_t>(outs));
    for (int32 i = 0; i < ins; ++i) inst->processor->getBusArrangement(Vst::kInput, i, inArr[static_cast<size_t>(i)]);
    for (int32 i = 0; i < outs; ++i) inst->processor->getBusArrangement(Vst::kOutput, i, outArr[static_cast<size_t>(i)]);
    auto wanted = inArr, wantedOut = outArr;
    const Vst::SpeakerArrangement ours = channels == 1 ? Vst::SpeakerArr::kMono : Vst::SpeakerArr::kStereo;
    if (ins > 0) wanted[0] = ours;
    wantedOut[0] = ours;
    if (inst->processor->setBusArrangements(wanted.data(), ins, wantedOut.data(), outs) != kResultOk && channels == 1) {
        if (ins > 0) wanted[0] = Vst::SpeakerArr::kStereo;
        wantedOut[0] = Vst::SpeakerArr::kStereo;
        inst->processor->setBusArrangements(wanted.data(), ins, wantedOut.data(), outs);
    }
    if (ins > 0) inst->component->activateBus(Vst::kAudio, Vst::kInput, 0, true);
    inst->component->activateBus(Vst::kAudio, Vst::kOutput, 0, true);
    Vst::SpeakerArrangement arr = 0;
    inst->pluginIn = ins > 0 && inst->processor->getBusArrangement(Vst::kInput, 0, arr) == kResultOk
                         ? static_cast<uint32_t>(Vst::SpeakerArr::getChannelCount(arr)) : 0;
    inst->pluginOut = inst->processor->getBusArrangement(Vst::kOutput, 0, arr) == kResultOk
                          ? static_cast<uint32_t>(Vst::SpeakerArr::getChannelCount(arr)) : 0;
    if (inst->pluginOut == 0 || inst->processor->canProcessSampleSize(Vst::kSample32) != kResultOk) return nullptr;

    Vst::ProcessSetup setup{Vst::kRealtime, Vst::kSample32, static_cast<int32>(maxFrames), rate};
    if (inst->processor->setupProcessing(setup) != kResultOk) return nullptr;
    if (inst->component->setActive(true) != kResultOk) return nullptr;
    inst->active = true;
    inst->latency = inst->processor->getLatencySamples();
    inst->ourChannels = channels;
    inst->maxFrames = maxFrames;
    inst->inData.assign(static_cast<size_t>(std::max(1u, inst->pluginIn)) * maxFrames, 0.0f);
    inst->outData.assign(static_cast<size_t>(inst->pluginOut) * maxFrames, 0.0f);
    for (uint32_t c = 0; c < std::max(1u, inst->pluginIn); ++c) inst->inPtrs.push_back(inst->inData.data() + static_cast<size_t>(c) * maxFrames);
    for (uint32_t c = 0; c < inst->pluginOut; ++c) inst->outPtrs.push_back(inst->outData.data() + static_cast<size_t>(c) * maxFrames);

    // Parameters, normalised 0..1 as VST3 has them.
    if (inst->controller) {
        const int32 n = inst->controller->getParameterCount();
        inst->names.reserve(static_cast<size_t>(std::max(0, n)));
        for (int32 i = 0; i < n; ++i) {
            Vst::ParameterInfo p{};
            if (inst->controller->getParameterInfo(i, p) != kResultOk) continue;
            inst->names.push_back(utf8(p.title));
            const uint32_t flags = ((p.flags & Vst::ParameterInfo::kIsReadOnly) ? FAIDER_PARAM_OUTPUT : 0u) |
                                   (p.stepCount == 1 ? FAIDER_PARAM_BOOLEAN : 0u);
            inst->infos.push_back({p.id, nullptr, "", 0.0f, 1.0f, std::clamp(static_cast<float>(p.defaultNormalizedValue), 0.0f, 1.0f), flags});
            inst->values.push_back(std::clamp(static_cast<float>(inst->controller->getParamNormalized(p.id)), 0.0f, 1.0f));
        }
        for (size_t i = 0; i < inst->infos.size(); ++i) inst->infos[i].name = inst->names[i].c_str();
    }
    return inst.release();
}

void destroy(void* self) { delete static_cast<Instance*>(self); }

void reset(void* self) {
    auto* inst = static_cast<Instance*>(self);
    // VST3 resets by going inactive and back.
    if (inst->processing) inst->processor->setProcessing(false);
    inst->component->setActive(false);
    inst->component->setActive(true);
    inst->processing = false;
}

void process(void* self, float* const* ch, uint32_t channels, uint32_t frames) {
    auto* inst = static_cast<Instance*>(self);
    if (!inst->processing) {
        inst->processor->setProcessing(true);  // (some plugins return kNotImplemented: that's fine)
        inst->processing = true;
    }
    frames = std::min(frames, inst->maxFrames);
    for (uint32_t p = 0; p < inst->pluginIn; ++p) std::memcpy(inst->inPtrs[p], ch[std::min(p, channels - 1)], sizeof(float) * frames);
    Vst::AudioBusBuffers in{}, out{};
    in.numChannels = static_cast<int32>(inst->pluginIn);
    in.channelBuffers32 = inst->inPtrs.data();
    out.numChannels = static_cast<int32>(inst->pluginOut);
    out.channelBuffers32 = inst->outPtrs.data();
    Vst::ProcessData data{};
    data.processMode = Vst::kRealtime;
    data.symbolicSampleSize = Vst::kSample32;
    data.numSamples = static_cast<int32>(frames);
    data.numInputs = inst->pluginIn ? 1 : 0;
    data.numOutputs = 1;
    data.inputs = inst->pluginIn ? &in : nullptr;
    data.outputs = &out;
    data.inputParameterChanges = &inst->changes;
    const tresult result = inst->processor->process(data);
    inst->changes.clear();
    if (result != kResultOk) return;  // (the sound passes as it came)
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
        int32 index = 0;
        if (Vst::IParamValueQueue* q = inst->changes.addParameterData(id, index)) q->addPoint(0, value, index);
        return;
    }
}

const faider_modifier_vtable kVtable = {sizeof(faider_modifier_vtable), create, destroy, reset, process, latency,
                                        paramCount, paramInfo, getParam, setParam, nullptr};

}  // namespace

const faider_modifier_vtable* vst3Vtable() { return &kVtable; }

std::vector<PluginInfo> scanVst3(const std::string& path, std::string& error) {
    std::vector<PluginInfo> out;
    auto module = loadVst3(path, error);
    if (!module) return out;
    IPluginFactory* factory = module->factory;
    PFactoryInfo fi{};
    factory->getFactoryInfo(&fi);
    IPluginFactory2* f2 = nullptr;
    factory->queryInterface(IPluginFactory2::iid, reinterpret_cast<void**>(&f2));
    const int32 n = factory->countClasses();
    for (int32 i = 0; i < n; ++i) {
        PClassInfo ci{};
        if (factory->getClassInfo(i, &ci) != kResultOk || std::strcmp(ci.category, kVstAudioEffectClass) != 0) continue;
        PluginInfo info;
        info.format = Format::Vst3;
        info.path = path;
        info.id = hexOf(ci.cid);
        info.name = ci.name;
        info.vendor = fi.vendor;
        PClassInfo2 c2{};
        if (f2 && f2->getClassInfo2(i, &c2) == kResultOk) {
            if (*c2.vendor) info.vendor = c2.vendor;
            info.version = c2.version;
        }
        // The channel counts need an instance.
        Vst::IComponent* component = nullptr;
        if (factory->createInstance(ci.cid, Vst::IComponent::iid, reinterpret_cast<void**>(&component)) == kResultOk && component) {
            if (component->initialize(&g_host) == kResultOk) {
                info.inputs = busChannels(component, Vst::kInput);
                info.outputs = busChannels(component, Vst::kOutput);
                component->terminate();
            }
            component->release();
        }
        out.push_back(std::move(info));
    }
    if (f2) f2->release();
    return out;
}

}  // namespace faider::hosts
