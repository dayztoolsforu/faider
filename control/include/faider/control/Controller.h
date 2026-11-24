#pragma once

// The control protocol: one set of JSON commands for everything outside the engine (the console,
// the WebSocket, OSC, OBS rules, Stream Deck). Every command is checked before anything changes;
// a reply is {"ok": true, ...} or {"ok": false, "error": "..."}, with the request's "id" echoed.
//
//   {"cmd":"graph"}                                   nodes, edges, keys, latencies
//   {"cmd":"apply","edits":[{"op":"addNode",...},...]} all or nothing (the graph's rules)
//       ops: addNode {id,kind,name,channels?,device?} removeNode {id} connect/disconnect {from,to}
//            connectKey/disconnectKey {from,to}
//   {"cmd":"stack","node":N}                           slots, parameters, levels
//   {"cmd":"setStack","node":N,"slots":[{"modifier":"dev.faider.gate","bypassed":false,"params":{"0":-40}}]}
//   {"cmd":"setParam","node":N,"slot":S,"param":P,"value":V}
//   {"cmd":"setBypassed","node":N,"slot":S,"bypassed":B}
//   {"cmd":"setFader","node":N,"db":D} / {"cmd":"setMute","node":N,"muted":B}   (after the stack)
//   {"cmd":"modifiers"}                                built-ins and catalogued plugins
//   {"cmd":"meters"}                                   every node's levels
//   {"cmd":"devices"} / {"cmd":"setVolume","device":ID,"value":V} / {"cmd":"setMuted",...}
//       / {"cmd":"setDefault","device":ID,"role":"console|multimedia|communications"}
//   {"cmd":"session"} / {"cmd":"loadSession","session":{...}}
//   {"cmd":"midiMappings"} / {"cmd":"midiMap","mapping":{source,target}} / {"cmd":"midiUnmap","index":I}
//       / {"cmd":"midiLearn","target":{action,node,slot?,param?}} (the next CC or note becomes its source)
//       / {"cmd":"midiCancelLearn"} / {"cmd":"midiDevices"}
//   {"cmd":"scenes"} / {"cmd":"sceneSave","name":N} / {"cmd":"sceneRecall","name":N,"glide":seconds?}
//       / {"cmd":"sceneDelete","name":N}: faders, mutes, sections in or out and parameters; a recall
//       switches mutes, sections, switches and choices at once and glides the rest
//   {"cmd":"record","node":N,"path":P} / {"cmd":"recordStop","node":N} / {"cmd":"recordings"}
//       a node's sound (after its fader) to a 32-bit float WAV
//   pads (a source node whose device is "pads"): {"cmd":"padLoad","node","pad","path"}
//       / {"cmd":"padTrigger","node","pad","gain"?} / {"cmd":"padStop","node","pad"?} / {"cmd":"pads","node"}
//   tape (device "tape"): {"cmd":"tapeAdd","node","path"} / tapeClear / tapePlay / tapePause / tapeNext
//       / {"cmd":"tape","node"} (playlist, playing, current, position)
//   {"cmd":"oscTargets"} / {"cmd":"oscTargetAdd","host":H,"port":P} / {"cmd":"oscTargetRemove","index":I}
//       every event, as OSC, to each target (/faider/fader i:node f:db, /faider/mute i:node T|F,
//       /faider/param i i i f, /faider/bypass i i T|F)
//   {"cmd":"obsConnect","host"?,"port"?,"password"?} / {"cmd":"obsStatus"} / {"cmd":"obsRules"}
//       / {"cmd":"obsRuleAdd","from":"obs","event":E,"match":{...},"command":{...}}
//       / {"cmd":"obsRuleAdd","from":"faider","match":{...},"request":R,"data":{...}}
//       / {"cmd":"obsRuleRemove","from":"obs"|"faider","index":I}
//
// Events: after each change the controller announces it ({"event":"fader","node","db"},
// "mute", "param", "bypass", "deviceMuted", "graph") to onEvent, WebSocket clients, OSC targets
// and OBS rules.
//
// Control thread only (it calls the engine's control side).

#include "faider/control/Midi.h"
#include "faider/control/Osc.h"
#include "faider/control/WebSocket.h"
#include "faider/devices/DeviceControl.h"
#include "faider/engine/Engine.h"
#include "faider/engine/Players.h"
#include "faider/engine/Recorder.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace faider::hosts {
class Catalog;
class Extensions;
}

namespace faider::control {

using Json = nlohmann::json;
class ObsClient;
class ObsBridge;

class Controller {
public:
    explicit Controller(engine::Engine& engine, devices::DeviceControl* devices = nullptr, hosts::Catalog* catalog = nullptr,
                        hosts::Extensions* extensions = nullptr);
    ~Controller();

    std::function<void(const Json&)> onEvent;

    Json handle(const Json& request);
    std::string handle(const std::string& request);  // (malformed JSON gets an error reply)

    // The command an OSC message stands for, if it's one Faider knows.
    static std::optional<Json> fromOsc(const OscMessage& message);

    // Answers everything waiting on the servers (either may be null), then housekeeping.
    void serve(WebSocketServer* ws, OscServer* osc);
    // Housekeeping: frees what the audio thread is done with; keeps latency compensation in step.
    void tick();

    // Called after the graph changes (apply, loadSession): the program binds devices to new nodes.
    std::function<void()> onGraphChanged;

    // A MIDI message from an input: learnt (if learning), else every mapping it matches is applied.
    void midi(const MidiMessage& message);
    void setMidiDevices(std::vector<std::string> names) { midiDevices_ = std::move(names); }
    // How pads and tape open files (the platform's decoder). Without it they can't load.
    void setAudioOpener(engine::AudioOpener opener) { opener_ = std::move(opener); }
    bool learning() const { return learning_.has_value(); }

    // A section's modifier, for what the protocol can't carry (its editor window). Control thread.
    modifiers::Modifier* modifier(uint32_t node, uint32_t slot) const;

    Json session() const;
    // Replaces the whole graph and its stacks (all or nothing). Empty string: done.
    std::string loadSession(const Json& session);

private:
    Json graphJson() const;
    Json stackJson(uint32_t node) const;
    const faider_modifier_descriptor* findModifier(const std::string& id) const;
    std::string buildStack(const graph::Node& node, const Json& slots, std::shared_ptr<modifiers::Stack>& out) const;

    engine::Engine& engine_;
    devices::DeviceControl* devices_;
    hosts::Catalog* catalog_;
    hosts::Extensions* extensions_;
    std::vector<MidiMapping> midi_;
    std::optional<MidiTarget> learning_;
    std::vector<std::string> midiDevices_;

    void emit(Json event);
    Json snapshot() const;
    std::string recall(const Json& scene, double glideSeconds);
    void glideStep();
    std::map<std::string, Json> scenes_;
    std::map<uint32_t, std::shared_ptr<engine::Recorder>> recordings_;
    engine::AudioOpener opener_;
    std::map<uint32_t, std::shared_ptr<engine::PadPlayer>> pads_;
    std::map<uint32_t, std::shared_ptr<engine::TapePlayer>> tapes_;
    void bindPlayers();
    engine::PadPlayer* padsOf(const Json& request);
    engine::TapePlayer* tapeOf(const Json& request);
    struct Glide {
        uint32_t node = 0, slot = 0, param = 0;
        bool fader = false;
        float from = 0.0f, to = 0.0f;
    };
    std::vector<Glide> glides_;
    double glideStart_ = 0.0, glideLength_ = 0.0;
    std::vector<Json> pending_;  // events not yet sent to WebSocket clients and OBS
    struct OscTarget {
        std::string host;
        uint16_t port;
    };
    std::vector<OscTarget> oscTargets_;
    std::unique_ptr<ObsClient> obs_;
    std::unique_ptr<ObsBridge> obsBridge_;
    std::string obsHost_ = "127.0.0.1";
    uint16_t obsPort_ = 4455;
};

}  // namespace faider::control
