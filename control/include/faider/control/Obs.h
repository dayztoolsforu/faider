#pragma once

// OBS Studio through obs-websocket 5 (built into OBS 28+): connect (with its password if set),
// make requests (mute an input, set its volume, read the scene), and receive events. ObsBridge
// turns OBS events into Faider commands by rules, e.g. "when OBS switches to the scene Gaming,
// run this command".

#include "faider/control/Controller.h"
#include "faider/control/WebSocket.h"

#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace faider::control {

class ObsClient {
public:
    // Default port 4455. A password is needed only if OBS has authentication switched on.
    bool connect(const std::string& host, uint16_t port, const std::string& password, std::string& error, int timeoutMs = 3000);
    void close() { socket_.close(); }
    bool connected() const { return socket_.connected(); }

    // A request and its reply's responseData (or an error). Events arriving meanwhile are kept.
    std::optional<Json> request(const std::string& type, const Json& data, std::string& error, int timeoutMs = 2000);
    bool setInputMute(const std::string& input, bool muted, std::string& error);
    bool setInputVolumeDb(const std::string& input, double db, std::string& error);
    std::optional<std::string> currentScene(std::string& error);

    // Events received so far ({"eventType":..., "eventData":...}); waits up to waitMs for one.
    std::vector<Json> takeEvents(int waitMs = 0);

    // obs-websocket's authentication string for a password, salt and challenge (exposed for checks).
    static std::string authFor(const std::string& password, const std::string& salt, const std::string& challenge);

private:
    void file(const Json& message);
    WebSocketClient socket_;
    std::deque<Json> events_;
    uint64_t nextId_ = 1;
};

struct ObsRule {
    std::string event;       // "CurrentProgramSceneChanged", "InputMuteStateChanged", ...
    Json match;              // fields eventData must have (e.g. {"sceneName": "Gaming"}); {} matches any
    Json command;            // the Faider command to run
};

// The other way: a Faider event (Controller events: fader, mute, param, bypass, deviceMuted)
// matching match sends OBS a request. In data, a string "$name" stands for the event's field
// (e.g. {"inputName": "Mic/Aux", "inputMuted": "$muted"}).
struct ObsOutRule {
    Json match;
    std::string request;
    Json data;
};

class ObsBridge {
public:
    ObsBridge(ObsClient& obs, Controller& controller) : obs_(obs), controller_(controller) {}
    void add(ObsRule rule) { rules_.push_back(std::move(rule)); }
    void add(ObsOutRule rule) { outRules_.push_back(std::move(rule)); }
    // Sends OBS what the rules say for one Faider event; returns how many requests it made.
    size_t forward(const Json& event, std::string& error);
    const std::vector<ObsRule>& rules() const { return rules_; }
    const std::vector<ObsOutRule>& outRules() const { return outRules_; }
    void clear() {
        rules_.clear();
        outRules_.clear();
    }
    void removeRule(size_t i) { if (i < rules_.size()) rules_.erase(rules_.begin() + static_cast<std::ptrdiff_t>(i)); }
    void removeOutRule(size_t i) { if (i < outRules_.size()) outRules_.erase(outRules_.begin() + static_cast<std::ptrdiff_t>(i)); }
    // Runs the rules for every event received since the last call; returns how many commands ran.
    // Control thread.
    size_t pump(int waitMs = 0);
    const std::vector<Json>& replies() const { return replies_; }  // the last pump's command replies

private:
    ObsClient& obs_;
    Controller& controller_;
    std::vector<ObsRule> rules_;
    std::vector<ObsOutRule> outRules_;
    std::vector<Json> replies_;
};

}  // namespace faider::control
