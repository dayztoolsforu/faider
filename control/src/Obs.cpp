#include "faider/control/Obs.h"

#include "faider/control/Crypto.h"

#define NOMINMAX
#include <windows.h>

#include <cmath>

namespace faider::control {

namespace {
// obs-websocket 5 opcodes
constexpr int kHello = 0, kIdentify = 1, kIdentified = 2, kEvent = 5, kRequest = 6, kResponse = 7;
constexpr int kSubscribeScenesAndInputs = (1 << 2) | (1 << 3);
}  // namespace

std::string ObsClient::authFor(const std::string& password, const std::string& salt, const std::string& challenge) {
    const std::string secret = base64(sha256(password + salt));
    return base64(sha256(secret + challenge));
}

void ObsClient::file(const Json& message) {
    if (message.value("op", -1) == kEvent && message.contains("d")) {
        events_.push_back(message["d"]);
        if (events_.size() > 1000) events_.pop_front();
    }
}

bool ObsClient::connect(const std::string& host, uint16_t port, const std::string& password, std::string& error, int timeoutMs) {
    events_.clear();
    if (!socket_.connect(host, port, "/", error, timeoutMs)) return false;
    auto hello = socket_.receive(timeoutMs);
    Json h = hello ? Json::parse(*hello, nullptr, false) : Json();
    if (h.is_discarded() || h.value("op", -1) != kHello) {
        close();
        error = "OBS didn't say hello (is this obs-websocket 5?)";
        return false;
    }
    Json identify = {{"rpcVersion", 1}, {"eventSubscriptions", kSubscribeScenesAndInputs}};
    if (h["d"].contains("authentication")) {
        if (password.empty()) {
            close();
            error = "OBS wants a password (Tools > WebSocket Server Settings)";
            return false;
        }
        const Json& a = h["d"]["authentication"];
        identify["authentication"] = authFor(password, a.value("salt", ""), a.value("challenge", ""));
    }
    socket_.send(Json{{"op", kIdentify}, {"d", identify}}.dump());
    const auto deadline = GetTickCount64() + static_cast<ULONGLONG>(timeoutMs);
    while (GetTickCount64() < deadline) {
        auto text = socket_.receive(50);
        if (!socket_.connected()) break;
        if (!text) continue;
        Json m = Json::parse(*text, nullptr, false);
        if (m.is_discarded()) continue;
        if (m.value("op", -1) == kIdentified) return true;
        file(m);
    }
    close();
    error = "OBS didn't accept Faider (a wrong password?)";
    return false;
}

std::optional<Json> ObsClient::request(const std::string& type, const Json& data, std::string& error, int timeoutMs) {
    if (!connected()) {
        error = "not connected to OBS";
        return std::nullopt;
    }
    const std::string id = std::to_string(nextId_++);
    socket_.send(Json{{"op", kRequest}, {"d", {{"requestType", type}, {"requestId", id}, {"requestData", data}}}}.dump());
    const auto deadline = GetTickCount64() + static_cast<ULONGLONG>(timeoutMs);
    while (GetTickCount64() < deadline) {
        auto text = socket_.receive(50);
        if (!connected()) break;
        if (!text) continue;
        Json m = Json::parse(*text, nullptr, false);
        if (m.is_discarded()) continue;
        if (m.value("op", -1) == kResponse && m["d"].value("requestId", "") == id) {
            const Json& status = m["d"]["requestStatus"];
            if (!status.value("result", false)) {
                error = type + " failed: " + status.value("comment", "code " + std::to_string(status.value("code", 0)));
                return std::nullopt;
            }
            return m["d"].value("responseData", Json::object());
        }
        file(m);
    }
    error = connected() ? type + ": no reply from OBS" : "OBS closed the connection";
    return std::nullopt;
}

bool ObsClient::setInputMute(const std::string& input, bool muted, std::string& error) {
    return request("SetInputMute", {{"inputName", input}, {"inputMuted", muted}}, error).has_value();
}

bool ObsClient::setInputVolumeDb(const std::string& input, double db, std::string& error) {
    if (!std::isfinite(db) || db > 26.0) {
        error = "volume out of range";
        return false;
    }
    return request("SetInputVolume", {{"inputName", input}, {"inputVolumeDb", std::max(-100.0, db)}}, error).has_value();
}

std::optional<std::string> ObsClient::currentScene(std::string& error) {
    auto r = request("GetCurrentProgramScene", Json::object(), error);
    if (!r) return std::nullopt;
    if (r->contains("currentProgramSceneName")) return (*r)["currentProgramSceneName"].get<std::string>();
    if (r->contains("sceneName")) return (*r)["sceneName"].get<std::string>();
    error = "OBS didn't name the scene";
    return std::nullopt;
}

std::vector<Json> ObsClient::takeEvents(int waitMs) {
    const auto deadline = GetTickCount64() + static_cast<ULONGLONG>(std::max(0, waitMs));
    do {
        auto text = socket_.receive(events_.empty() ? 20 : 0);
        if (text) {
            Json m = Json::parse(*text, nullptr, false);
            if (!m.is_discarded()) file(m);
            continue;
        }
    } while (events_.empty() && connected() && GetTickCount64() < deadline);
    std::vector<Json> out(events_.begin(), events_.end());
    events_.clear();
    return out;
}

size_t ObsBridge::forward(const Json& event, std::string& error) {
    size_t sent = 0;
    for (const ObsOutRule& rule : outRules_) {
        bool matches = true;
        for (const auto& [key, value] : rule.match.items()) matches = matches && event.contains(key) && event[key] == value;
        if (!matches) continue;
        Json data = rule.data;
        for (auto& [key, value] : data.items())
            if (value.is_string() && value.get<std::string>().rfind("$", 0) == 0) {
                const std::string field = value.get<std::string>().substr(1);
                if (event.contains(field)) value = event[field];
            }
        if (obs_.request(rule.request, data, error, 500)) ++sent;
    }
    return sent;
}

size_t ObsBridge::pump(int waitMs) {
    replies_.clear();
    size_t ran = 0;
    for (const Json& event : obs_.takeEvents(waitMs))
        for (const ObsRule& rule : rules_) {
            if (event.value("eventType", "") != rule.event) continue;
            const Json data = event.value("eventData", Json::object());
            bool matches = true;
            for (const auto& [key, value] : rule.match.items()) matches = matches && data.contains(key) && data[key] == value;
            if (!matches) continue;
            replies_.push_back(controller_.handle(rule.command));
            ++ran;
        }
    return ran;
}

}  // namespace faider::control
