#pragma once

// OSC 1.0 over UDP on 127.0.0.1: messages in (bundles unpacked), and building messages out.
//   /faider/param  i:node i:slot i:param f:value
//   /faider/bypass i:node i:slot i|T|F:on
//   /faider/volume s:device f:value(0..1)
//   /faider/mute   s:device i|T|F:on
// Each becomes the same JSON command the WebSocket takes (Controller::fromOsc).

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace faider::control {

using OscArg = std::variant<int32_t, float, std::string, bool>;

struct OscMessage {
    std::string address;
    std::vector<OscArg> args;
};

// Messages in one packet (a message, or a bundle of them, nested bundles too). Empty if malformed.
std::vector<OscMessage> parseOsc(const uint8_t* data, size_t size);
std::string buildOsc(const OscMessage& message);

class OscServer {
public:
    ~OscServer() { stop(); }
    // 0: any free port. Without network, only programs on this PC reach it; with it, any device
    // that can reach this PC (a tablet on the same network) can.
    bool start(uint16_t port, std::string& error, bool network = false);
    bool network() const { return network_; }
    void stop();
    uint16_t port() const { return port_; }
    std::vector<OscMessage> take();
    uint32_t malformed() const { return malformed_.load(); }

private:
    uint16_t port_ = 0;
    bool network_ = false;
    uintptr_t socket_ = ~uintptr_t(0);
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::vector<OscMessage> inbox_;
    std::atomic<uint32_t> malformed_{0};
};

// Sends one OSC message by UDP (for tests and for talking to other OSC programs).
bool sendOsc(const std::string& host, uint16_t port, const OscMessage& message);

}  // namespace faider::control
