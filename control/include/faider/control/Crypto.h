#pragma once

// What the WebSocket handshake (SHA-1) and obs-websocket's authentication (SHA-256) need, and base64.
// Not for anything secret-keeping beyond that.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace faider::control {

std::array<uint8_t, 20> sha1(const std::string& data);
std::array<uint8_t, 32> sha256(const std::string& data);
std::string base64(const uint8_t* data, size_t size);
template <size_t N>
std::string base64(const std::array<uint8_t, N>& a) {
    return base64(a.data(), a.size());
}
std::string hex(const uint8_t* data, size_t size);
// Decodes base64 (padding optional); false if it isn't base64.
bool unbase64(const std::string& text, std::vector<uint8_t>& out);

}  // namespace faider::control
