#include "faider/control/WebSocket.h"

#include "faider/control/Crypto.h"

#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <cctype>
#include <random>

namespace faider::control {

namespace {

constexpr size_t kMaxMessage = 1 << 20;
const uintptr_t kNone = ~uintptr_t(0);

struct WinsockUser {
    WinsockUser() {
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
    }
    ~WinsockUser() { WSACleanup(); }
};

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A header's value from an HTTP head (case-insensitive name), or empty.
std::string header(const std::string& head, const std::string& name) {
    const std::string h = lower(head), n = "\r\n" + lower(name) + ":";
    const size_t at = h.find(n);
    if (at == std::string::npos) return {};
    size_t from = at + n.size();
    const size_t to = head.find("\r\n", from);
    while (from < to && head[from] == ' ') ++from;
    return head.substr(from, to - from);
}

std::string frame(const std::string& payload, uint8_t opcode, bool mask) {
    std::string f;
    f += static_cast<char>(0x80 | opcode);
    const size_t n = payload.size();
    const uint8_t maskBit = mask ? 0x80 : 0;
    if (n < 126) f += static_cast<char>(maskBit | n);
    else if (n < 65536) {
        f += static_cast<char>(maskBit | 126);
        f += static_cast<char>(n >> 8);
        f += static_cast<char>(n & 0xFF);
    } else {
        f += static_cast<char>(maskBit | 127);
        for (int i = 7; i >= 0; --i) f += static_cast<char>((static_cast<uint64_t>(n) >> (8 * i)) & 0xFF);
    }
    if (!mask) return f + payload;
    static std::mt19937 random{std::random_device{}()};
    uint8_t key[4];
    for (auto& k : key) k = static_cast<uint8_t>(random());
    for (auto k : key) f += static_cast<char>(k);
    for (size_t i = 0; i < n; ++i) f += static_cast<char>(static_cast<uint8_t>(payload[i]) ^ key[i % 4]);
    return f;
}

// One frame from the front of `buffer` (consumed), if it's all there. -1: a protocol error.
int parseFrame(std::string& buffer, uint8_t& opcode, bool& fin, std::string& payload) {
    if (buffer.size() < 2) return 0;
    const auto* b = reinterpret_cast<const uint8_t*>(buffer.data());
    fin = (b[0] & 0x80) != 0;
    opcode = b[0] & 0x0F;
    const bool masked = (b[1] & 0x80) != 0;
    uint64_t n = b[1] & 0x7F;
    size_t at = 2;
    if (n == 126) {
        if (buffer.size() < 4) return 0;
        n = (static_cast<uint64_t>(b[2]) << 8) | b[3];
        at = 4;
    } else if (n == 127) {
        if (buffer.size() < 10) return 0;
        n = 0;
        for (int i = 0; i < 8; ++i) n = (n << 8) | b[2 + i];
        at = 10;
    }
    if (n > kMaxMessage) return -1;
    const size_t need = at + (masked ? 4 : 0) + static_cast<size_t>(n);
    if (buffer.size() < need) return 0;
    payload.assign(buffer, at + (masked ? 4 : 0), static_cast<size_t>(n));
    if (masked)
        for (size_t i = 0; i < payload.size(); ++i) payload[i] = static_cast<char>(static_cast<uint8_t>(payload[i]) ^ b[at + i % 4]);
    buffer.erase(0, need);
    return 1;
}

void sendAll(uintptr_t s, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        const int n = ::send(static_cast<SOCKET>(s), data.data() + sent, static_cast<int>(data.size() - sent), 0);
        if (n == SOCKET_ERROR) {
            if (WSAGetLastError() == WSAEWOULDBLOCK) {
                fd_set w;
                FD_ZERO(&w);
                FD_SET(static_cast<SOCKET>(s), &w);
                timeval tv{0, 50000};
                select(0, nullptr, &w, nullptr, &tv);
                continue;
            }
            return;
        }
        sent += static_cast<size_t>(n);
    }
}

}  // namespace

std::string acceptKeyFor(const std::string& clientKey) {
    return base64(sha1(clientKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
}

bool originAllowed(const std::string& origin) {
    if (origin.empty() || origin == "null") return true;
    const std::string o = lower(origin);
    for (const char* ok : {"http://localhost", "https://localhost", "http://127.0.0.1", "https://127.0.0.1", "file://"})
        if (o.rfind(ok, 0) == 0) {
            const std::string rest = o.substr(std::string(ok).size());
            if (rest.empty() || rest[0] == ':' || rest[0] == '/' || std::string(ok) == "file://") return true;
        }
    return false;
}

// ---- server ----

bool WebSocketServer::start(uint16_t port, std::string& error) {
    stop();
    static WinsockUser winsock;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        error = "couldn't make a socket";
        return false;
    }
    BOOL exclusive = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof exclusive);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // this machine only
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == SOCKET_ERROR || listen(s, 8) == SOCKET_ERROR) {
        error = "port " + std::to_string(port) + " is in use";
        closesocket(s);
        return false;
    }
    int len = sizeof addr;
    getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);
    listener_ = static_cast<uintptr_t>(s);
    stop_ = false;
    thread_ = std::thread([this] { run(); });
    return true;
}

void WebSocketServer::stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    if (listener_ != kNone) closesocket(static_cast<SOCKET>(listener_));
    listener_ = kNone;
}

std::vector<WebSocketServer::Message> WebSocketServer::take() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Message> out;
    out.swap(inbox_);
    return out;
}

std::vector<uint64_t> WebSocketServer::takeJoined() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<uint64_t> out;
    out.swap(joined_);
    return out;
}

void WebSocketServer::send(uint64_t client, const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    outbox_.push_back({client, text});
}

void WebSocketServer::broadcast(const std::string& text) { send(0, text); }

void WebSocketServer::run() {
    struct Client {
        uint64_t id;
        SOCKET socket;
        bool open = false;
        std::string in, partial;
        uint8_t partialOpcode = 0;
    };
    std::vector<Client> clients;
    uint64_t nextId = 1;
    auto drop = [&](size_t i) {
        closesocket(clients[i].socket);
        clients.erase(clients.begin() + static_cast<std::ptrdiff_t>(i));
    };
    while (!stop_.load()) {
        // Sends queued by the control thread.
        std::deque<Message> out;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            out.swap(outbox_);
        }
        for (const Message& m : out)
            for (const Client& c : clients)
                if (c.open && (m.client == 0 || m.client == c.id)) sendAll(static_cast<uintptr_t>(c.socket), frame(m.text, 0x1, false));

        fd_set read;
        FD_ZERO(&read);
        FD_SET(static_cast<SOCKET>(listener_), &read);
        for (const Client& c : clients) FD_SET(c.socket, &read);
        timeval tv{0, 10000};
        if (select(0, &read, nullptr, nullptr, &tv) == SOCKET_ERROR) continue;

        if (FD_ISSET(static_cast<SOCKET>(listener_), &read)) {
            SOCKET s = accept(static_cast<SOCKET>(listener_), nullptr, nullptr);
            if (s != INVALID_SOCKET && clients.size() < 32) {
                u_long nonBlocking = 1;
                ioctlsocket(s, FIONBIO, &nonBlocking);
                clients.push_back({nextId++, s});
            } else if (s != INVALID_SOCKET) {
                closesocket(s);
            }
        }
        for (size_t i = 0; i < clients.size();) {
            Client& c = clients[i];
            if (!FD_ISSET(c.socket, &read)) {
                ++i;
                continue;
            }
            char buffer[8192];
            const int n = recv(c.socket, buffer, sizeof buffer, 0);
            if (n <= 0) {
                drop(i);
                continue;
            }
            c.in.append(buffer, static_cast<size_t>(n));
            bool dropped = false;
            if (!c.open) {
                const size_t end = c.in.find("\r\n\r\n");
                if (end == std::string::npos) {
                    if (c.in.size() > 16384) dropped = true;
                } else {
                    const std::string head = c.in.substr(0, end + 2);
                    c.in.erase(0, end + 4);
                    const std::string key = header(head, "Sec-WebSocket-Key");
                    const bool upgrade = lower(header(head, "Upgrade")) == "websocket" && !key.empty() && head.rfind("GET ", 0) == 0;
                    if (!upgrade || !originAllowed(header(head, "Origin"))) {
                        sendAll(static_cast<uintptr_t>(c.socket), "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                        ++refused_;
                        dropped = true;
                    } else {
                        sendAll(static_cast<uintptr_t>(c.socket), "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                                                  "Sec-WebSocket-Accept: " + acceptKeyFor(key) + "\r\n\r\n");
                        c.open = true;
                        std::lock_guard<std::mutex> lock(mutex_);
                        joined_.push_back(c.id);
                    }
                }
            }
            while (c.open && !dropped) {
                uint8_t opcode = 0;
                bool fin = false;
                std::string payload;
                const int r = parseFrame(c.in, opcode, fin, payload);
                if (r == 0) break;
                if (r < 0) {
                    dropped = true;
                    break;
                }
                if (opcode == 0x8) {  // close
                    sendAll(static_cast<uintptr_t>(c.socket), frame({}, 0x8, false));
                    dropped = true;
                } else if (opcode == 0x9) {
                    sendAll(static_cast<uintptr_t>(c.socket), frame(payload, 0xA, false));
                } else if (opcode == 0x1 || opcode == 0x2 || opcode == 0x0) {
                    if (opcode != 0x0) c.partialOpcode = opcode, c.partial.clear();
                    c.partial += payload;
                    if (c.partial.size() > kMaxMessage) dropped = true;
                    else if (fin && c.partialOpcode == 0x1) {
                        std::lock_guard<std::mutex> lock(mutex_);
                        inbox_.push_back({c.id, c.partial});
                    }
                }
            }
            if (dropped) drop(i);
            else ++i;
        }
        clientCount_ = static_cast<size_t>(std::count_if(clients.begin(), clients.end(), [](const Client& c) { return c.open; }));
    }
    for (Client& c : clients) closesocket(c.socket);
    clientCount_ = 0;
}

// ---- client ----

bool WebSocketClient::connect(const std::string& host, uint16_t port, const std::string& path, std::string& error, int timeoutMs,
                              const std::string& origin) {
    close();
    static WinsockUser winsock;
    addrinfo hints{}, *found = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found) != 0 || !found) {
        error = "can't find " + host;
        return false;
    }
    SOCKET s = socket(found->ai_family, found->ai_socktype, found->ai_protocol);
    const int connected = ::connect(s, found->ai_addr, static_cast<int>(found->ai_addrlen));
    freeaddrinfo(found);
    if (s == INVALID_SOCKET || connected == SOCKET_ERROR) {
        if (s != INVALID_SOCKET) closesocket(s);
        error = "nothing is listening on " + host + ":" + std::to_string(port);
        return false;
    }
    socket_ = static_cast<uintptr_t>(s);
    std::mt19937 random{std::random_device{}()};
    uint8_t raw[16];
    for (auto& b : raw) b = static_cast<uint8_t>(random());
    const std::string key = base64(raw, sizeof raw);
    std::string request = "GET " + path + " HTTP/1.1\r\nHost: " + host + ":" + std::to_string(port) +
                          "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key + "\r\nSec-WebSocket-Version: 13\r\n";
    if (!origin.empty()) request += "Origin: " + origin + "\r\n";
    sendAll(socket_, request + "\r\n");

    // The response head.
    const auto deadline = GetTickCount64() + static_cast<ULONGLONG>(timeoutMs);
    while (buffer_.find("\r\n\r\n") == std::string::npos) {
        fd_set r;
        FD_ZERO(&r);
        FD_SET(s, &r);
        timeval tv{0, 20000};
        if (select(0, &r, nullptr, nullptr, &tv) > 0) {
            char chunk[4096];
            const int n = recv(s, chunk, sizeof chunk, 0);
            if (n <= 0) break;
            buffer_.append(chunk, static_cast<size_t>(n));
        }
        if (GetTickCount64() > deadline) break;
    }
    const size_t end = buffer_.find("\r\n\r\n");
    if (end == std::string::npos) {
        close();
        error = "no handshake from the server";
        return false;
    }
    const std::string head = buffer_.substr(0, end + 2);
    buffer_.erase(0, end + 4);
    if (head.find(" 101 ") == std::string::npos || header(head, "Sec-WebSocket-Accept") != acceptKeyFor(key)) {
        close();
        error = "the server refused the WebSocket (" + head.substr(0, head.find("\r\n")) + ")";
        return false;
    }
    return true;
}

bool WebSocketClient::send(const std::string& text) {
    if (!connected()) return false;
    sendAll(socket_, frame(text, 0x1, true));
    return true;
}

bool WebSocketClient::readFrame(std::string& out, int timeoutMs) {
    const auto deadline = GetTickCount64() + static_cast<ULONGLONG>(std::max(0, timeoutMs));
    std::string partial;
    for (;;) {
        uint8_t opcode = 0;
        bool fin = false;
        std::string payload;
        const int r = parseFrame(buffer_, opcode, fin, payload);
        if (r < 0) {
            close();
            return false;
        }
        if (r > 0) {
            if (opcode == 0x8) {
                close();
                return false;
            }
            if (opcode == 0x9) {
                sendAll(socket_, frame(payload, 0xA, true));
                continue;
            }
            if (opcode == 0x1 || opcode == 0x0) {
                partial += payload;
                if (fin) {
                    out = partial;
                    return true;
                }
            }
            continue;
        }
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(static_cast<SOCKET>(socket_), &rs);
        timeval tv{0, 10000};
        if (select(0, &rs, nullptr, nullptr, &tv) > 0) {
            char chunk[8192];
            const int n = recv(static_cast<SOCKET>(socket_), chunk, sizeof chunk, 0);
            if (n <= 0) {
                close();
                return false;
            }
            buffer_.append(chunk, static_cast<size_t>(n));
        } else if (GetTickCount64() > deadline) {
            return false;  // (nothing whole yet; a half frame stays buffered)
        }
    }
}

std::optional<std::string> WebSocketClient::receive(int timeoutMs) {
    if (!connected()) return std::nullopt;
    std::string out;
    if (readFrame(out, timeoutMs)) return out;
    return std::nullopt;
}

void WebSocketClient::close() {
    if (socket_ != kNone) {
        closesocket(static_cast<SOCKET>(socket_));
        socket_ = kNone;
    }
    buffer_.clear();
}

}  // namespace faider::control
