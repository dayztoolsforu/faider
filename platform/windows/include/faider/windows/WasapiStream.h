#pragma once

// One WASAPI shared-mode stream (render, capture, or loopback of a render device), float32
// interleaved at the device's own rate and channel count. Everything COM happens on the stream's
// own thread (MMCSS "Pro Audio"), which also runs the callback.

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>

namespace faider::windows {

class WasapiStream {
public:
    enum class Mode { Render, Capture, Loopback };
    struct Format {
        double rate = 0.0;
        uint32_t channels = 0;
        uint32_t bufferFrames = 0;  // the most one callback may be given
    };
    // Render: fill `interleaved` (frames x channels). Capture/loopback: read it.
    using Callback = std::function<void(float* interleaved, uint32_t frames, uint32_t channels)>;

    WasapiStream() = default;
    ~WasapiStream() { close(); }
    WasapiStream(const WasapiStream&) = delete;
    WasapiStream& operator=(const WasapiStream&) = delete;

    // Opens the endpoint (deviceId empty: Windows' default for the mode) and reports its format.
    // The stream doesn't run until start().
    bool open(const std::string& deviceId, Mode mode, Callback callback, std::string& error);
    const Format& format() const { return format_; }
    void start();
    void close();

    uint64_t callbacks() const { return callbacks_.load(); }
    uint64_t frames() const { return frames_.load(); }

private:
    void run(std::string deviceId, Mode mode);

    Callback callback_;
    Format format_;
    std::thread thread_;
    std::atomic<int> state_{0};  // 0 opening, 1 open (waiting), 2 failed, 3 running
    std::atomic<bool> stop_{false}, go_{false};
    std::string error_;
    std::atomic<uint64_t> callbacks_{0}, frames_{0};
};

}  // namespace faider::windows
