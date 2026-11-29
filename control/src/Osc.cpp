#include "faider/control/Osc.h"

#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstring>

namespace faider::control {

namespace {

struct WinsockUser {
    WinsockUser() {
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
    }
    ~WinsockUser() { WSACleanup(); }
};

size_t pad4(size_t n) { return (n + 3) & ~size_t(3); }

bool readString(const uint8_t* d, size_t size, size_t& at, std::string& out) {
    const size_t start = at;
    while (at < size && d[at] != 0) ++at;
    if (at >= size) return false;
    out.assign(reinterpret_cast<const char*>(d + start), at - start);
    at = start + pad4(at - start + 1);
    return at <= size;
}

bool readInt(const uint8_t* d, size_t size, size_t& at, uint32_t& out) {
    if (at + 4 > size) return false;
    out = (static_cast<uint32_t>(d[at]) << 24) | (static_cast<uint32_t>(d[at + 1]) << 16) | (static_cast<uint32_t>(d[at + 2]) << 8) | d[at + 3];
    at += 4;
    return true;
}

bool parseInto(const uint8_t* d, size_t size, std::vector<OscMessage>& out, int depth) {
    if (depth > 8 || size < 4) return false;
    size_t at = 0;
    std::string head;
    if (!readString(d, size, at, head)) return false;
    if (head == "#bundle") {
        at += 8;  // time tag (ignored: everything now)
        while (at < size) {
            uint32_t n = 0;
            if (!readInt(d, size, at, n) || at + n > size || !parseInto(d + at, n, out, depth + 1)) return false;
            at += n;
        }
        return true;
    }
    if (head.empty() || head[0] != '/') return false;
    OscMessage m;
    m.address = head;
    std::string tags;
    if (at < size && !readString(d, size, at, tags)) return false;
    for (size_t i = 1; i < tags.size(); ++i) {
        uint32_t raw = 0;
        switch (tags[i]) {
            case 'i':
                if (!readInt(d, size, at, raw)) return false;
                m.args.emplace_back(static_cast<int32_t>(raw));
                break;
            case 'f': {
                if (!readInt(d, size, at, raw)) return false;
                float f;
                std::memcpy(&f, &raw, 4);
                m.args.emplace_back(f);
                break;
            }
            case 's': {
                std::string s;
                if (!readString(d, size, at, s)) return false;
                m.args.emplace_back(s);
                break;
            }
            case 'T': m.args.emplace_back(true); break;
            case 'F': m.args.emplace_back(false); break;
            default: return false;  // (types Faider doesn't take)
        }
    }
    out.push_back(std::move(m));
    return true;
}

void putString(std::string& out, const std::string& s) {
    out += s;
    out.append(pad4(s.size() + 1) - s.size(), '\0');
}
void putInt(std::string& out, uint32_t v) {
    for (int i = 3; i >= 0; --i) out += static_cast<char>((v >> (8 * i)) & 0xFF);
}

}  // namespace

std::vector<OscMessage> parseOsc(const uint8_t* data, size_t size) {
    std::vector<OscMessage> out;
    if (!parseInto(data, size, out, 0)) out.clear();
    return out;
}

std::string buildOsc(const OscMessage& m) {
    std::string out, tags = ",", body;
    for (const OscArg& a : m.args) {
        if (auto* i = std::get_if<int32_t>(&a)) {
            tags += 'i';
            putInt(body, static_cast<uint32_t>(*i));
        } else if (auto* f = std::get_if<float>(&a)) {
            tags += 'f';
            uint32_t raw;
            std::memcpy(&raw, f, 4);
            putInt(body, raw);
        } else if (auto* s = std::get_if<std::string>(&a)) {
            tags += 's';
            putString(body, *s);
        } else if (auto* b = std::get_if<bool>(&a)) {
            tags += *b ? 'T' : 'F';
        }
    }
    putString(out, m.address);
    putString(out, tags);
    return out + body;
}

bool OscServer::start(uint16_t port, std::string& error, bool network) {
    stop();
    static WinsockUser winsock;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(network ? INADDR_ANY : INADDR_LOOPBACK);  // (network: other devices too)
    network_ = network;
    if (s == INVALID_SOCKET || bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == SOCKET_ERROR) {
        if (s != INVALID_SOCKET) closesocket(s);
        error = "OSC port " + std::to_string(port) + " is in use";
        return false;
    }
    int len = sizeof addr;
    getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);
    socket_ = static_cast<uintptr_t>(s);
    stop_ = false;
    thread_ = std::thread([this] {
        std::vector<uint8_t> buffer(65536);
        while (!stop_.load()) {
            fd_set r;
            FD_ZERO(&r);
            FD_SET(static_cast<SOCKET>(socket_), &r);
            timeval tv{0, 20000};
            if (select(0, &r, nullptr, nullptr, &tv) <= 0) continue;
            const int n = recv(static_cast<SOCKET>(socket_), reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0);
            if (n <= 0) continue;
            auto messages = parseOsc(buffer.data(), static_cast<size_t>(n));
            if (messages.empty()) {
                ++malformed_;
                continue;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& m : messages) inbox_.push_back(std::move(m));
        }
    });
    return true;
}

void OscServer::stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    if (socket_ != ~uintptr_t(0)) closesocket(static_cast<SOCKET>(socket_));
    socket_ = ~uintptr_t(0);
}

std::vector<OscMessage> OscServer::take() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<OscMessage> out;
    out.swap(inbox_);
    return out;
}

bool sendOsc(const std::string& host, uint16_t port, const OscMessage& message) {
    static WinsockUser winsock;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, host.c_str(), &addr.sin_addr);
    const std::string packet = buildOsc(message);
    const int sent = sendto(s, packet.data(), static_cast<int>(packet.size()), 0, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
    closesocket(s);
    return sent == static_cast<int>(packet.size());
}

}  // namespace faider::control
