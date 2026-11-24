#include "faider/control/Controller.h"

#include "faider/control/Crypto.h"
#include "faider/control/Obs.h"

#include <chrono>

#include "faider/hosts/Catalog.h"
#include "faider/hosts/Extensions.h"
#include "faider/modifiers/Builtins.h"

namespace faider::control {

namespace {

using graph::NodeId;
using graph::NodeKind;

const char* kindName(NodeKind k) {
    switch (k) {
        case NodeKind::Source: return "source";
        case NodeKind::Channel: return "channel";
        case NodeKind::Bus: return "bus";
        case NodeKind::Output: return "output";
    }
    return "?";
}

std::optional<NodeKind> kindOf(const std::string& s) {
    if (s == "source") return NodeKind::Source;
    if (s == "channel") return NodeKind::Channel;
    if (s == "bus") return NodeKind::Bus;
    if (s == "output") return NodeKind::Output;
    return std::nullopt;
}

Json fail(const std::string& why) { return {{"ok", false}, {"error", why}}; }

// A JSON field, checked: throws with a readable message (caught by handle).
template <class T>
T field(const Json& j, const char* name) {
    if (!j.is_object() || !j.contains(name)) throw std::runtime_error(std::string("missing \"") + name + "\"");
    try {
        return j.at(name).get<T>();
    } catch (const Json::exception&) {
        throw std::runtime_error(std::string("\"") + name + "\" has the wrong type");
    }
}

uint32_t nodeIdField(const Json& j, const char* name) {
    const auto v = field<int64_t>(j, name);
    if (v <= 0 || v > 0xFFFFFFFFLL) throw std::runtime_error(std::string("\"") + name + "\" isn't a node id");
    return static_cast<uint32_t>(v);
}

graph::Edit editOf(const Json& e) {
    const auto op = field<std::string>(e, "op");
    if (op == "addNode") {
        graph::Node n;
        n.id = NodeId{nodeIdField(e, "id")};
        auto kind = kindOf(field<std::string>(e, "kind"));
        if (!kind) throw std::runtime_error("unknown node kind");
        n.kind = *kind;
        n.name = field<std::string>(e, "name");
        n.channels = e.contains("channels") ? field<uint32_t>(e, "channels") : 2;
        if (e.contains("device")) n.deviceKey = field<std::string>(e, "device");
        return graph::AddNode{n};
    }
    if (op == "removeNode") return graph::RemoveNode{NodeId{nodeIdField(e, "id")}};
    const NodeId from{nodeIdField(e, "from")}, to{nodeIdField(e, "to")};
    if (op == "connect") return graph::Connect{from, to};
    if (op == "disconnect") return graph::Disconnect{from, to};
    if (op == "connectKey") return graph::ConnectKey{from, to};
    if (op == "disconnectKey") return graph::DisconnectKey{from, to};
    throw std::runtime_error("unknown edit \"" + op + "\"");
}

Json paramsOf(const modifiers::Modifier& m) {
    Json params = Json::array();
    for (uint32_t i = 0; i < m.paramCount(); ++i) {
        faider_param_info p{};
        if (!m.paramInfo(i, p)) continue;
        const float value = m.param(p.id);
        Json j = {{"id", p.id}, {"name", p.name}, {"unit", p.unit}, {"min", p.min_value}, {"max", p.max_value},
                  {"default", p.default_value}, {"value", value},
                  {"switch", (p.flags & FAIDER_PARAM_BOOLEAN) != 0}, {"stepped", (p.flags & FAIDER_PARAM_STEPPED) != 0},
                  {"readOnly", (p.flags & FAIDER_PARAM_OUTPUT) != 0}};
        std::string text;
        if (m.paramText(p.id, value, text)) j["text"] = text;
        // A choice: each of its (up to 32) values by name, if the modifier names them all.
        if ((p.flags & FAIDER_PARAM_STEPPED) && p.max_value - p.min_value < 32.0f) {
            Json choices = Json::array();
            for (float v = p.min_value; v <= p.max_value + 0.5f; v += 1.0f) {
                std::string label;
                if (!m.paramText(p.id, v, label)) {
                    choices = nullptr;
                    break;
                }
                choices.push_back(label);
            }
            if (!choices.is_null()) j["choices"] = choices;
        }
        params.push_back(j);
    }
    return params;
}

}  // namespace

Controller::Controller(engine::Engine& engine, devices::DeviceControl* devices, hosts::Catalog* catalog,
                       hosts::Extensions* extensions)
    : engine_(engine), devices_(devices), catalog_(catalog), extensions_(extensions), obs_(std::make_unique<ObsClient>()),
      obsBridge_(std::make_unique<ObsBridge>(*obs_, *this)) {}

Controller::~Controller() = default;

void Controller::bindPlayers() {
    for (const auto& n : engine_.graph().nodes()) {
        if (n.kind != NodeKind::Source) continue;
        if (n.deviceKey == "pads" && !pads_.count(n.id.value)) {
            pads_[n.id.value] = std::make_shared<engine::PadPlayer>(opener_, engine_.sampleRate());
            engine_.attachSource(n.id, pads_[n.id.value]);
        }
        if (n.deviceKey == "tape" && !tapes_.count(n.id.value)) {
            tapes_[n.id.value] = std::make_shared<engine::TapePlayer>(opener_, engine_.sampleRate());
            engine_.attachSource(n.id, tapes_[n.id.value]);
        }
    }
    std::erase_if(pads_, [&](const auto& p) { return !engine_.graph().find(NodeId{p.first}); });
    std::erase_if(tapes_, [&](const auto& p) { return !engine_.graph().find(NodeId{p.first}); });
}

engine::PadPlayer* Controller::padsOf(const Json& request) {
    auto it = pads_.find(nodeIdField(request, "node"));
    if (it == pads_.end()) throw std::runtime_error("that node isn't pads (a source whose device is \"pads\")");
    return it->second.get();
}

engine::TapePlayer* Controller::tapeOf(const Json& request) {
    auto it = tapes_.find(nodeIdField(request, "node"));
    if (it == tapes_.end()) throw std::runtime_error("that node isn't a tape (a source whose device is \"tape\")");
    return it->second.get();
}

void Controller::emit(Json event) {
    // OSC targets at once (UDP: nothing to wait for).
    std::optional<OscMessage> osc;
    const std::string kind = event.value("event", "");
    if (kind == "fader") osc = OscMessage{"/faider/fader", {static_cast<int32_t>(event["node"].get<uint32_t>()), event["db"].get<float>()}};
    else if (kind == "mute") osc = OscMessage{"/faider/mute", {static_cast<int32_t>(event["node"].get<uint32_t>()), event["muted"].get<bool>()}};
    else if (kind == "param")
        osc = OscMessage{"/faider/param", {static_cast<int32_t>(event["node"].get<uint32_t>()), static_cast<int32_t>(event["slot"].get<uint32_t>()),
                                          static_cast<int32_t>(event["param"].get<uint32_t>()), event["value"].get<float>()}};
    else if (kind == "bypass")
        osc = OscMessage{"/faider/bypass", {static_cast<int32_t>(event["node"].get<uint32_t>()), static_cast<int32_t>(event["slot"].get<uint32_t>()),
                                           event["bypassed"].get<bool>()}};
    if (osc)
        for (const auto& t : oscTargets_) sendOsc(t.host, t.port, *osc);
    if (onEvent) onEvent(event);
    pending_.push_back(std::move(event));
}

const faider_modifier_descriptor* Controller::findModifier(const std::string& id) const {
    if (auto* d = builtin::find(id.c_str())) return d;
    if (extensions_)
        if (auto* d = extensions_->find(id)) return d;
    return catalog_ ? catalog_->find(id) : nullptr;
}

Json Controller::graphJson() const {
    Json nodes = Json::array(), edges = Json::array();
    for (const auto& n : engine_.graph().nodes()) {
        Json j = {{"id", n.id.value}, {"kind", kindName(n.kind)}, {"name", n.name}, {"channels", n.channels}, {"latency", n.latencyFrames}};
        if (!n.deviceKey.empty()) j["device"] = n.deviceKey;
        if (n.kind != NodeKind::Source) {
            j["fader"] = engine_.fader(n.id);
            j["muted"] = engine_.muted(n.id);
        }
        nodes.push_back(j);
    }
    for (const auto& e : engine_.graph().edges()) edges.push_back({{"from", e.from.value}, {"to", e.to.value}, {"key", e.key}});
    return {{"nodes", nodes}, {"edges", edges}};
}

Json Controller::stackJson(uint32_t node) const {
    auto stack = engine_.stack(NodeId{node});
    Json slots = Json::array();
    if (!stack) return slots;
    for (size_t i = 0; i < stack->size(); ++i) {
        const auto& m = stack->at(i);
        slots.push_back({{"modifier", m.id()}, {"name", m.name()}, {"bypassed", m.bypassed.load()}, {"latency", m.latencyFrames()},
                         {"editor", m.hasEditor()},
                         {"level", m.level()}, {"params", paramsOf(m)}});
    }
    return slots;
}

std::string Controller::buildStack(const graph::Node& node, const Json& slots, std::shared_ptr<modifiers::Stack>& out) const {
    if (!slots.is_array()) return "\"slots\" isn't a list";
    auto stack = std::make_shared<modifiers::Stack>(engine_.sampleRate(), engine_.maxFrames(), node.channels);
    for (size_t i = 0; i < slots.size(); ++i) {
        const Json& s = slots[i];
        const std::string id = field<std::string>(s, "modifier");
        const auto* d = findModifier(id);
        if (!d) return "slot " + std::to_string(i) + ": no modifier \"" + id + "\"";
        if (auto e = stack->insert(stack->size(), d); e != modifiers::LoadError::None)
            return "slot " + std::to_string(i) + " (" + id + "): " + modifiers::toString(e);
        auto& m = stack->at(stack->size() - 1);
        // Its own state first (a plugin's), then the parameters over it.
        if (s.contains("state")) {
            std::vector<uint8_t> state;
            if (!s["state"].is_string() || !unbase64(s["state"].get<std::string>(), state))
                return "slot " + std::to_string(i) + ": \"state\" isn't base64";
            if (!m.loadState(state.data(), state.size())) return "slot " + std::to_string(i) + " ("+ id + "): its state was refused";
        }
        if (s.contains("params")) {
            if (!s["params"].is_object()) return "slot " + std::to_string(i) + ": \"params\" isn't an object";
            for (const auto& [key, value] : s["params"].items()) {
                uint32_t param = 0;
                try {
                    param = static_cast<uint32_t>(std::stoul(key));
                } catch (...) {
                    return "slot " + std::to_string(i) + ": parameter \"" + key + "\" isn't a number";
                }
                if (!value.is_number() || !m.setParam(param, value.get<float>()))
                    return "slot " + std::to_string(i) + ": parameter " + key + " can't be set to " + value.dump();
            }
        }
        if (s.contains("bypassed")) stack->setBypassed(stack->size() - 1, field<bool>(s, "bypassed"));
    }
    out = std::move(stack);
    return {};
}

Json Controller::handle(const Json& request) {
    Json reply;
    try {
        const auto cmd = field<std::string>(request, "cmd");
        if (cmd == "graph") {
            reply = graphJson();
        } else if (cmd == "apply") {
            const Json& list = request.at("edits");
            if (!list.is_array()) throw std::runtime_error("\"edits\" isn't a list");
            std::vector<graph::Edit> edits;
            for (const Json& e : list) edits.push_back(editOf(e));
            if (auto rejection = engine_.apply(edits))
                return fail(std::string("edit ") + std::to_string(rejection->editIndex) + ": " + graph::toString(rejection->error));
            bindPlayers();
            if (onGraphChanged) onGraphChanged();
            emit({{"event", "graph"}});
        } else if (cmd == "stack") {
            const uint32_t node = nodeIdField(request, "node");
            if (!engine_.graph().find(NodeId{node})) return fail("no such node");
            auto stack = engine_.stack(NodeId{node});
            reply = {{"node", node}, {"slots", stackJson(node)}, {"input", stack ? stack->inputLevel() : 0.0f}};
        } else if (cmd == "setStack") {
            const uint32_t node = nodeIdField(request, "node");
            const graph::Node* n = engine_.graph().find(NodeId{node});
            if (!n) return fail("no such node");
            if (n->kind == NodeKind::Source) return fail("a source has no stack");
            std::shared_ptr<modifiers::Stack> stack;
            if (auto why = buildStack(*n, request.at("slots"), stack); !why.empty()) return fail(why);
            if (engine_.setStack(NodeId{node}, stack) != engine::EngineError::None) return fail("the stack doesn't fit the node");
            emit({{"event", "stack"}, {"node", node}});
        } else if (cmd == "setParam" || cmd == "setBypassed") {
            const uint32_t node = nodeIdField(request, "node");
            const auto slot = field<uint32_t>(request, "slot");
            auto stack = engine_.stack(NodeId{node});
            if (!stack || slot >= stack->size()) return fail("no such slot");
            engine::EngineError e;
            if (cmd == "setParam") {
                const auto param = field<uint32_t>(request, "param");
                const auto value = field<float>(request, "value");
                // Checked here so a bad request is refused now, not dropped on the audio thread.
                faider_param_info info{};
                bool found = false;
                for (uint32_t i = 0; i < stack->at(slot).paramCount() && !found; ++i)
                    found = stack->at(slot).paramInfo(i, info) && info.id == param;
                if (!found) return fail("no such parameter");
                if (info.flags & FAIDER_PARAM_OUTPUT) return fail("that parameter is read-only");
                if (!(value == value)) return fail("not a number");
                e = engine_.setParam(NodeId{node}, slot, param, value);
                if (e == engine::EngineError::None)
                    emit({{"event", "param"}, {"node", node}, {"slot", slot}, {"param", param}, {"value", value}});
            } else {
                const bool bypassed = field<bool>(request, "bypassed");
                e = engine_.setBypassed(NodeId{node}, slot, bypassed);
                if (e == engine::EngineError::None) emit({{"event", "bypass"}, {"node", node}, {"slot", slot}, {"bypassed", bypassed}});
            }
            if (e == engine::EngineError::QueueFull) return fail("busy: try again");
            if (e != engine::EngineError::None) return fail("no such slot");
        } else if (cmd == "setFader" || cmd == "setMute") {
            const uint32_t node = nodeIdField(request, "node");
            const engine::EngineError e = cmd == "setFader" ? engine_.setFader(NodeId{node}, field<float>(request, "db"))
                                                          : engine_.setMuted(NodeId{node}, field<bool>(request, "muted"));
            if (e == engine::EngineError::UnknownNode) return fail("no such node");
            if (e != engine::EngineError::None) return fail("a source has no fader");
            if (cmd == "setFader") emit({{"event", "fader"}, {"node", node}, {"db", engine_.fader(NodeId{node})}});
            else emit({{"event", "mute"}, {"node", node}, {"muted", engine_.muted(NodeId{node})}});
        } else if (cmd == "modifiers") {
            Json list = Json::array();
            for (const auto* d : builtin::all()) list.push_back({{"id", d->id}, {"name", d->name}, {"vendor", d->vendor}, {"builtin", true}});
            if (extensions_)
                for (const auto* d : extensions_->all())
                    list.push_back({{"id", d->id}, {"name", d->name}, {"vendor", d->vendor}, {"builtin", false}, {"format", "extension"}});
            if (catalog_)
                for (const auto* d : catalog_->all())
                    list.push_back({{"id", d->id}, {"name", d->name}, {"vendor", d->vendor}, {"builtin", false},
                                    {"format", hosts::toString(hosts::infoOf(d)->format)}});
            reply["modifiers"] = list;
        } else if (cmd == "meters") {
            Json nodes = Json::object();
            for (const auto& n : engine_.graph().nodes()) {
                auto stack = engine_.stack(n.id);
                if (!stack) continue;
                Json slots = Json::array();
                for (size_t i = 0; i < stack->size(); ++i) slots.push_back(stack->at(i).level());
                nodes[std::to_string(n.id.value)] = {{"input", stack->inputLevel()}, {"level", engine_.level(n.id)},
                                                     {"output", stack->size() ? stack->at(stack->size() - 1).level() : stack->inputLevel()},
                                                     {"slots", slots}};
            }
            reply["meters"] = nodes;
        } else if (cmd == "devices" || cmd == "setVolume" || cmd == "setMuted" || cmd == "setDefault") {
            if (!devices_) return fail("device control isn't available");
            if (cmd == "devices") {
                Json list = Json::array();
                for (const auto& d : devices_->backend().list()) {
                    Json j = {{"id", d.id}, {"name", d.name}, {"flow", d.flow == devices::Flow::Render ? "playback" : "recording"}, {"present", d.present}};
                    if (auto s = devices_->backend().state(d.id)) {
                        j["volume"] = s->volume;
                        j["muted"] = s->muted;
                        j["default"] = {{"console", s->defaultFor[0]}, {"multimedia", s->defaultFor[1]}, {"communications", s->defaultFor[2]}};
                    }
                    list.push_back(j);
                }
                reply["devices"] = list;
            } else {
                const auto id = field<std::string>(request, "device");
                devices::DeviceError e = devices::DeviceError::None;
                if (cmd == "setVolume") e = devices_->setVolume(id, field<float>(request, "value"));
                else if (cmd == "setMuted") e = devices_->setMuted(id, field<bool>(request, "muted"));
                else {
                    const auto role = field<std::string>(request, "role");
                    const int r = role == "console" ? 0 : role == "multimedia" ? 1 : role == "communications" ? 2 : -1;
                    if (r < 0) return fail("unknown role");
                    e = devices_->setDefault(id, static_cast<devices::Role>(r));
                }
                if (e != devices::DeviceError::None) return fail(devices::toString(e));
                if (cmd == "setMuted") emit({{"event", "deviceMuted"}, {"device", id}, {"muted", field<bool>(request, "muted")}});
            }
        } else if (cmd == "midiMappings") {
            Json list = Json::array();
            for (const auto& m : midi_) list.push_back(toJson(m));
            reply["mappings"] = list;
            reply["learning"] = learning_.has_value();
        } else if (cmd == "midiMap") {
            MidiMapping m = mappingFromJson(request.at("mapping"));
            if (!engine_.graph().find(NodeId{m.target.node})) return fail("no such node");
            midi_.push_back(m);
            reply["index"] = midi_.size() - 1;
        } else if (cmd == "midiUnmap") {
            const auto index = field<size_t>(request, "index");
            if (index >= midi_.size()) return fail("no such mapping");
            midi_.erase(midi_.begin() + static_cast<std::ptrdiff_t>(index));
        } else if (cmd == "midiLearn") {
            MidiTarget t = targetFromJson(request.at("target"));
            if (!engine_.graph().find(NodeId{t.node})) return fail("no such node");
            learning_ = t;
        } else if (cmd == "midiCancelLearn") {
            learning_.reset();
        } else if (cmd == "midiDevices") {
            reply["devices"] = midiDevices_;
        } else if (cmd == "scenes") {
            Json names = Json::array();
            for (const auto& [name, scene] : scenes_) names.push_back(name);
            reply["scenes"] = names;
            reply["gliding"] = !glides_.empty();
        } else if (cmd == "sceneSave") {
            const auto name = field<std::string>(request, "name");
            if (name.empty()) return fail("a scene needs a name");
            scenes_[name] = snapshot();
        } else if (cmd == "sceneRecall") {
            const auto name = field<std::string>(request, "name");
            auto it = scenes_.find(name);
            if (it == scenes_.end()) return fail("no scene called " + name);
            const double glide = request.value("glide", 0.0);
            if (!(glide >= 0.0 && glide <= 60.0)) return fail("glide is 0..60 seconds");
            if (auto why = recall(it->second, glide); !why.empty()) return fail(why);
            emit({{"event", "scene"}, {"name", name}});
        } else if (cmd == "sceneDelete") {
            if (!scenes_.erase(field<std::string>(request, "name"))) return fail("no such scene");
        } else if (cmd == "record") {
            const uint32_t node = nodeIdField(request, "node");
            const graph::Node* n = engine_.graph().find(NodeId{node});
            if (!n) return fail("no such node");
            if (recordings_.count(node) && recordings_[node]->recording()) return fail("already recording that");
            auto recorder = std::make_shared<engine::Recorder>();
            std::string why;
            if (!recorder->start(field<std::string>(request, "path"), n->channels, engine_.sampleRate(), why)) return fail(why);
            engine_.setTap(NodeId{node}, recorder);
            recordings_[node] = recorder;
            emit({{"event", "recording"}, {"node", node}, {"recording", true}});
        } else if (cmd == "recordStop") {
            const uint32_t node = nodeIdField(request, "node");
            auto it = recordings_.find(node);
            if (it == recordings_.end()) return fail("not recording that");
            engine_.setTap(NodeId{node}, nullptr);
            it->second->stop();  // (the audio thread may still hold it a block longer: its writes are ignored)
            reply["path"] = it->second->path();
            reply["seconds"] = it->second->seconds();
            reply["dropped"] = it->second->framesDropped();
            recordings_.erase(it);
            emit({{"event", "recording"}, {"node", node}, {"recording", false}});
        } else if (cmd == "recordings") {
            Json list = Json::array();
            for (const auto& [node, r] : recordings_)
                list.push_back({{"node", node}, {"path", r->path()}, {"seconds", r->seconds()}, {"dropped", r->framesDropped()},
                                {"recording", r->recording()}});
            reply["recordings"] = list;
        } else if (cmd == "padLoad") {
            auto* p = padsOf(request);
            if (!opener_) return fail("there's no file decoder here");
            std::string why;
            if (!p->load(field<uint32_t>(request, "pad"), field<std::string>(request, "path"), why)) return fail(why);
        } else if (cmd == "padTrigger") {
            const auto pad = field<uint32_t>(request, "pad");
            if (!padsOf(request)->trigger(pad, request.value("gain", 1.0f))) return fail("pad " + std::to_string(pad) + " is empty");
            emit({{"event", "pad"}, {"node", request["node"]}, {"pad", pad}});
        } else if (cmd == "padStop") {
            padsOf(request)->stop(request.value("pad", engine::PadPlayer::kPads));
        } else if (cmd == "pads") {
            auto* p = padsOf(request);
            Json list = Json::array();
            for (uint32_t i = 0; i < engine::PadPlayer::kPads; ++i)
                if (!p->path(i).empty()) list.push_back({{"pad", i}, {"path", p->path(i)}, {"seconds", p->seconds(i)}});
            reply["pads"] = list;
            reply["voices"] = p->voices();
        } else if (cmd == "tapeAdd") {
            if (!opener_) return fail("there's no file decoder here");
            tapeOf(request)->add(field<std::string>(request, "path"));
        } else if (cmd == "tapeClear") {
            tapeOf(request)->clear();
        } else if (cmd == "tapePlay" || cmd == "tapePause") {
            tapeOf(request)->play(cmd == "tapePlay");
            emit({{"event", "tape"}, {"node", request["node"]}, {"playing", cmd == "tapePlay"}});
        } else if (cmd == "tapeNext") {
            tapeOf(request)->next();
        } else if (cmd == "tape") {
            auto* t = tapeOf(request);
            reply["playlist"] = t->playlist();
            reply["playing"] = t->playing();
            reply["current"] = t->current();
            reply["position"] = t->position();
            if (auto e = t->lastError(); !e.empty()) reply["warning"] = e;
        } else if (cmd == "oscTargets") {
            Json list = Json::array();
            for (const auto& t : oscTargets_) list.push_back({{"host", t.host}, {"port", t.port}});
            reply["targets"] = list;
        } else if (cmd == "oscTargetAdd") {
            const auto host = field<std::string>(request, "host");
            const auto port = field<int>(request, "port");
            if (host.empty() || port <= 0 || port > 65535) return fail("a target is a host and a port (1..65535)");
            oscTargets_.push_back({host, static_cast<uint16_t>(port)});
        } else if (cmd == "oscTargetRemove") {
            const auto index = field<size_t>(request, "index");
            if (index >= oscTargets_.size()) return fail("no such target");
            oscTargets_.erase(oscTargets_.begin() + static_cast<std::ptrdiff_t>(index));
        } else if (cmd == "obsConnect") {
            obsHost_ = request.value("host", obsHost_);
            obsPort_ = static_cast<uint16_t>(request.value("port", static_cast<int>(obsPort_)));
            std::string why;
            if (!obs_->connect(obsHost_, obsPort_, request.value("password", ""), why, 2000)) return fail(why);
        } else if (cmd == "obsStatus") {
            reply["connected"] = obs_->connected();
            reply["host"] = obsHost_;
            reply["port"] = obsPort_;
        } else if (cmd == "obsRules") {
            Json in = Json::array(), out = Json::array();
            for (const auto& r : obsBridge_->rules()) in.push_back({{"event", r.event}, {"match", r.match}, {"command", r.command}});
            for (const auto& r : obsBridge_->outRules()) out.push_back({{"match", r.match}, {"request", r.request}, {"data", r.data}});
            reply["fromObs"] = in;
            reply["fromFaider"] = out;
        } else if (cmd == "obsRuleAdd") {
            const auto from = field<std::string>(request, "from");
            if (from == "obs") {
                const Json match = request.value("match", Json::object()), command = request.at("command");
                if (!match.is_object() || !command.is_object()) return fail("match and command are objects");
                obsBridge_->add(ObsRule{field<std::string>(request, "event"), match, command});
            } else if (from == "faider") {
                const Json match = request.value("match", Json::object()), data = request.value("data", Json::object());
                if (!match.is_object() || !data.is_object()) return fail("match and data are objects");
                obsBridge_->add(ObsOutRule{match, field<std::string>(request, "request"), data});
            } else {
                return fail("\"from\" is obs or faider");
            }
        } else if (cmd == "obsRuleRemove") {
            const auto from = field<std::string>(request, "from");
            const auto index = field<size_t>(request, "index");
            const size_t count = from == "obs" ? obsBridge_->rules().size() : obsBridge_->outRules().size();
            if (index >= count) return fail("no such rule");
            if (from == "obs") obsBridge_->removeRule(index);
            else obsBridge_->removeOutRule(index);
        } else if (cmd == "session") {
            reply["session"] = session();
        } else if (cmd == "loadSession") {
            if (auto why = loadSession(request.at("session")); !why.empty()) return fail(why);
        } else {
            return fail("unknown command \"" + cmd + "\"");
        }
    } catch (const std::exception& e) {
        return fail(e.what());
    }
    reply["ok"] = true;
    return reply;
}

std::string Controller::handle(const std::string& request) {
    Json parsed = Json::parse(request, nullptr, false);
    Json reply = parsed.is_discarded() ? fail("not JSON") : handle(parsed);
    if (!parsed.is_discarded() && parsed.is_object() && parsed.contains("id")) reply["id"] = parsed["id"];
    return reply.dump();
}

std::optional<Json> Controller::fromOsc(const OscMessage& m) {
    auto num = [&](size_t i) -> std::optional<double> {
        if (i >= m.args.size()) return std::nullopt;
        if (auto* v = std::get_if<int32_t>(&m.args[i])) return *v;
        if (auto* v = std::get_if<float>(&m.args[i])) return *v;
        return std::nullopt;
    };
    auto flag = [&](size_t i) -> std::optional<bool> {
        if (i >= m.args.size()) return std::nullopt;
        if (auto* v = std::get_if<bool>(&m.args[i])) return *v;
        if (auto n = num(i)) return *n >= 0.5;
        return std::nullopt;
    };
    auto text = [&](size_t i) -> std::optional<std::string> {
        if (i < m.args.size())
            if (auto* v = std::get_if<std::string>(&m.args[i])) return *v;
        return std::nullopt;
    };
    if (m.address == "/faider/param" && num(0) && num(1) && num(2) && num(3))
        return Json{{"cmd", "setParam"}, {"node", static_cast<int64_t>(*num(0))}, {"slot", static_cast<int64_t>(*num(1))},
                    {"param", static_cast<int64_t>(*num(2))}, {"value", *num(3)}};
    if (m.address == "/faider/bypass" && num(0) && num(1) && flag(2))
        return Json{{"cmd", "setBypassed"}, {"node", static_cast<int64_t>(*num(0))}, {"slot", static_cast<int64_t>(*num(1))}, {"bypassed", *flag(2)}};
    if (m.address == "/faider/volume" && text(0) && num(1)) return Json{{"cmd", "setVolume"}, {"device", *text(0)}, {"value", *num(1)}};
    if (m.address == "/faider/mute" && text(0) && flag(1)) return Json{{"cmd", "setMuted"}, {"device", *text(0)}, {"muted", *flag(1)}};
    return std::nullopt;
}

void Controller::serve(WebSocketServer* ws, OscServer* osc) {
    if (ws)
        for (const auto& m : ws->take()) ws->send(m.client, handle(m.text));
    if (osc)
        for (const auto& m : osc->take())
            if (auto command = fromOsc(m)) handle(*command);
    if (obs_->connected()) obsBridge_->pump(0);  // OBS events -> Faider commands (which may add events)
    std::vector<Json> events;
    events.swap(pending_);
    for (const Json& e : events) {
        if (ws) ws->broadcast(e.dump());
        std::string why;
        if (obs_->connected()) obsBridge_->forward(e, why);
    }
    tick();
}

void Controller::tick() {
    glideStep();
    engine_.refreshLatency();
    engine_.collect();
}

void Controller::midi(const MidiMessage& m) {
    const bool isNote = (m.status & 0xF0) == 0x90, isCc = m.isCc();
    if (!isNote && !isCc) return;
    if (learning_) {
        if (isNote && !m.isNoteOn()) return;  // (a note's release teaches nothing)
        MidiMapping learnt;
        learnt.source = {m.device, m.channel(), isNote, m.data1};
        learnt.target = *learning_;
        learning_.reset();
        midi_.push_back(learnt);
        return;
    }
    for (const auto& map : midi_) {
        if (!map.source.matches(m)) continue;
        const MidiTarget& t = map.target;
        const int v = m.data2;
        if (isNote && !m.isNoteOn()) continue;  // notes act on press
        if (t.action == "fader") {
            if (isCc) handle(Json{{"cmd", "setFader"}, {"node", t.node}, {"db", faderDbFor(v)}});
        } else if (t.action == "mute") {
            const bool muted = isNote ? !engine_.muted(NodeId{t.node}) : v >= 64;
            handle(Json{{"cmd", "setMute"}, {"node", t.node}, {"muted", muted}});
        } else if (t.action == "bypass") {
            auto stack = engine_.stack(NodeId{t.node});
            if (!stack || t.slot >= stack->size()) continue;
            const bool bypassed = isNote ? !stack->at(t.slot).bypassed.load() : v >= 64;
            handle(Json{{"cmd", "setBypassed"}, {"node", t.node}, {"slot", t.slot}, {"bypassed", bypassed}});
        } else if (t.action == "pad") {
            if (v > 0) handle(Json{{"cmd", "padTrigger"}, {"node", t.node}, {"pad", t.param}, {"gain", static_cast<float>(v) / 127.0f}});
        } else if (t.action == "param") {
            auto stack = engine_.stack(NodeId{t.node});
            if (!stack || t.slot >= stack->size()) continue;
            const auto& mod = stack->at(t.slot);
            faider_param_info p{};
            bool found = false;
            for (uint32_t i = 0; i < mod.paramCount() && !found; ++i) found = mod.paramInfo(i, p) && p.id == t.param;
            if (!found) continue;
            float value = p.min_value + (p.max_value - p.min_value) * static_cast<float>(v) / 127.0f;
            if (isNote) value = mod.param(p.id) > (p.min_value + p.max_value) * 0.5f ? p.min_value : p.max_value;  // a note flips it
            handle(Json{{"cmd", "setParam"}, {"node", t.node}, {"slot", t.slot}, {"param", t.param}, {"value", value}});
        }
    }
}

namespace {
double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace

Json Controller::snapshot() const {
    Json nodes = Json::object();
    for (const auto& n : engine_.graph().nodes()) {
        if (n.kind == NodeKind::Source) continue;
        Json slots = Json::array();
        if (auto stack = engine_.stack(n.id))
            for (size_t i = 0; i < stack->size(); ++i) {
                const auto& m = stack->at(i);
                Json params = Json::object();
                for (uint32_t k = 0; k < m.paramCount(); ++k) {
                    faider_param_info p{};
                    if (m.paramInfo(k, p) && !(p.flags & FAIDER_PARAM_OUTPUT)) params[std::to_string(p.id)] = m.param(p.id);
                }
                slots.push_back({{"modifier", m.id()}, {"bypassed", m.bypassed.load()}, {"params", params}});
            }
        nodes[std::to_string(n.id.value)] = {{"fader", engine_.fader(n.id)}, {"muted", engine_.muted(n.id)}, {"slots", slots}};
    }
    return nodes;
}

std::string Controller::recall(const Json& scene, double glideSeconds) {
    glides_.clear();
    for (const auto& [key, s] : scene.items()) {
        const NodeId id{static_cast<uint32_t>(std::stoul(key))};
        if (!engine_.graph().find(id)) continue;  // (gone since: left out)
        engine_.setMuted(id, s.value("muted", false));
        glides_.push_back({id.value, 0, 0, true, engine_.fader(id), s.value("fader", 0.0f)});
        auto stack = engine_.stack(id);
        if (!stack) continue;
        const Json slots = s.value("slots", Json::array());
        for (size_t i = 0; i < slots.size() && i < stack->size(); ++i) {
            const auto& m = stack->at(i);
            if (slots[i].value("modifier", "") != m.id()) continue;  // a different section there now: left alone
            engine_.setBypassed(id, static_cast<uint32_t>(i), slots[i].value("bypassed", false));
            const Json params = slots[i].value("params", Json::object());  // (items() needs it to outlive the loop)
            for (const auto& [pk, value] : params.items()) {
                const auto param = static_cast<uint32_t>(std::stoul(pk));
                faider_param_info p{};
                bool found = false;
                for (uint32_t k = 0; k < m.paramCount() && !found; ++k) found = m.paramInfo(k, p) && p.id == param;
                if (!found || (p.flags & FAIDER_PARAM_OUTPUT)) continue;
                if (p.flags & (FAIDER_PARAM_BOOLEAN | FAIDER_PARAM_STEPPED)) engine_.setParam(id, static_cast<uint32_t>(i), param, value.get<float>());
                else glides_.push_back({id.value, static_cast<uint32_t>(i), param, false, m.param(param), value.get<float>()});
            }
        }
    }
    glideStart_ = now();
    glideLength_ = glideSeconds;
    glideStep();
    return {};
}

// A step of the glide in progress (straight lines; faders in dB). Control thread.
void Controller::glideStep() {
    if (glides_.empty()) return;
    const double t = glideLength_ <= 0.0 ? 1.0 : std::min(1.0, (now() - glideStart_) / glideLength_);
    for (const Glide& g : glides_) {
        const float v = g.from + (g.to - g.from) * static_cast<float>(t);
        if (g.fader) engine_.setFader(NodeId{g.node}, v);
        else engine_.setParam(NodeId{g.node}, g.slot, g.param, v);
    }
    if (t >= 1.0) glides_.clear();
}

modifiers::Modifier* Controller::modifier(uint32_t node, uint32_t slot) const {
    auto stack = engine_.stackForControl(NodeId{node});
    return stack && slot < stack->size() ? &stack->at(slot) : nullptr;
}

Json Controller::session() const {
    Json s = graphJson();
    s["version"] = 1;
    Json stacks = Json::object();
    for (const auto& n : engine_.graph().nodes()) {
        auto stack = engine_.stack(n.id);
        if (!stack || stack->size() == 0) continue;
        Json slots = Json::array();
        for (size_t i = 0; i < stack->size(); ++i) {
            const auto& m = stack->at(i);
            Json params = Json::object();
            for (uint32_t k = 0; k < m.paramCount(); ++k) {
                faider_param_info p{};
                if (m.paramInfo(k, p) && !(p.flags & FAIDER_PARAM_OUTPUT)) params[std::to_string(p.id)] = m.param(p.id);
            }
            Json slot = {{"modifier", m.id()}, {"bypassed", m.bypassed.load()}, {"params", params}};
            std::vector<uint8_t> state;
            if (m.saveState(state) && !state.empty()) slot["state"] = base64(state.data(), state.size());
            slots.push_back(slot);
        }
        stacks[std::to_string(n.id.value)] = slots;
    }
    s["stacks"] = stacks;
    Json midi = Json::array();
    for (const auto& m : midi_) midi.push_back(toJson(m));
    s["midi"] = midi;
    Json osc = Json::array();
    for (const auto& t : oscTargets_) osc.push_back({{"host", t.host}, {"port", t.port}});
    s["oscTargets"] = osc;
    Json in = Json::array(), out = Json::array();
    for (const auto& r : obsBridge_->rules()) in.push_back({{"event", r.event}, {"match", r.match}, {"command", r.command}});
    for (const auto& r : obsBridge_->outRules()) out.push_back({{"match", r.match}, {"request", r.request}, {"data", r.data}});
    s["obs"] = {{"host", obsHost_}, {"port", obsPort_}, {"fromObs", in}, {"fromFaider", out}};  // (never the password)
    Json scenes = Json::object();
    for (const auto& [name, scene] : scenes_) scenes[name] = scene;
    s["scenes"] = scenes;
    Json players = Json::object();
    for (const auto& [node, p] : pads_) {
        Json list = Json::object();
        for (uint32_t i = 0; i < engine::PadPlayer::kPads; ++i)
            if (!p->path(i).empty()) list[std::to_string(i)] = p->path(i);
        players[std::to_string(node)]["pads"] = list;
    }
    for (const auto& [node, t] : tapes_) players[std::to_string(node)]["tape"] = t->playlist();
    s["players"] = players;
    return s;
}

std::string Controller::loadSession(const Json& s) {
    try {
        if (!s.is_object() || field<int>(s, "version") != 1) return "not a version 1 session";
        // Everything is checked and built before anything changes.
        std::vector<graph::Edit> edits;
        for (const auto& n : engine_.graph().nodes()) edits.push_back(graph::RemoveNode{n.id});
        std::vector<graph::Node> nodes;
        for (const Json& n : s.at("nodes")) {
            Json add = n;
            add["op"] = "addNode";
            auto e = editOf(add);
            nodes.push_back(std::get<graph::AddNode>(e).node);
            edits.push_back(e);
        }
        for (const Json& e : s.at("edges")) {
            Json edge = e;
            edge["op"] = e.value("key", false) ? "connectKey" : "connect";
            edits.push_back(editOf(edge));
        }
        auto check = graph::Graph{}.apply(std::vector<graph::Edit>(edits.begin() + static_cast<std::ptrdiff_t>(engine_.graph().nodes().size()), edits.end()));
        if (!check.succeeded()) return std::string("the session's graph is invalid: ") + graph::toString(check.rejection().error);
        std::vector<std::pair<NodeId, std::shared_ptr<modifiers::Stack>>> stacks;
        if (s.contains("stacks"))
            for (const auto& [key, slots] : s["stacks"].items()) {
                const NodeId id{static_cast<uint32_t>(std::stoul(key))};
                const graph::Node* node = check.value().find(id);
                if (!node || node->kind == NodeKind::Source) return "a stack for node " + key + ", which can't have one";
                std::shared_ptr<modifiers::Stack> stack;
                if (auto why = buildStack(*node, slots, stack); !why.empty()) return "node " + key + ": " + why;
                stacks.emplace_back(id, std::move(stack));
            }
        std::vector<MidiMapping> midi;
        if (s.contains("midi"))
            for (const Json& m : s["midi"]) midi.push_back(mappingFromJson(m));
        if (auto rejection = engine_.apply(edits)) return std::string("the session couldn't be applied: ") + graph::toString(rejection->error);
        midi_ = std::move(midi);
        learning_.reset();
        scenes_.clear();
        glides_.clear();
        if (s.contains("scenes"))
            for (const auto& [name, scene] : s["scenes"].items()) scenes_[name] = scene;
        oscTargets_.clear();
        if (s.contains("oscTargets"))
            for (const Json& t : s["oscTargets"]) oscTargets_.push_back({t.value("host", "127.0.0.1"), static_cast<uint16_t>(t.value("port", 0))});
        obsBridge_->clear();
        if (s.contains("obs")) {
            const Json& o = s["obs"];
            obsHost_ = o.value("host", obsHost_);
            obsPort_ = static_cast<uint16_t>(o.value("port", static_cast<int>(obsPort_)));
            for (const Json& r : o.value("fromObs", Json::array()))
                obsBridge_->add(ObsRule{r.value("event", ""), r.value("match", Json::object()), r.value("command", Json::object())});
            for (const Json& r : o.value("fromFaider", Json::array()))
                obsBridge_->add(ObsOutRule{r.value("match", Json::object()), r.value("request", ""), r.value("data", Json::object())});
        }
        for (auto& [id, stack] : stacks) engine_.setStack(id, stack);
        for (const Json& n : s.at("nodes")) {
            const NodeId id{nodeIdField(n, "id")};
            if (n.contains("fader")) engine_.setFader(id, field<float>(n, "fader"));
            if (n.contains("muted")) engine_.setMuted(id, field<bool>(n, "muted"));
        }
        bindPlayers();
        if (s.contains("players"))
            for (const auto& [key, p] : s["players"].items()) {
                const uint32_t node = static_cast<uint32_t>(std::stoul(key));
                std::string why;  // (a file gone since is left out, not a reason to refuse the session)
                if (auto it = pads_.find(node); it != pads_.end() && p.contains("pads"))
                    for (const auto& [pad, path] : p["pads"].items()) it->second->load(static_cast<uint32_t>(std::stoul(pad)), path.get<std::string>(), why);
                if (auto it = tapes_.find(node); it != tapes_.end() && p.contains("tape"))
                    for (const Json& path : p["tape"]) it->second->add(path.get<std::string>());
            }
        if (onGraphChanged) onGraphChanged();
        return {};
    } catch (const std::exception& e) {
        return std::string("the session is malformed: ") + e.what();
    }
}

}  // namespace faider::control
