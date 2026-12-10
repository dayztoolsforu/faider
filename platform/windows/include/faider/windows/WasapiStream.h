#pragma once

// One WASAPI shared-mode stream (render, capture, loopback of a render device, or one app's sound
// by process loopback), float32 interleaved at the stream's rate and channel count. Everything COM
// happens on the stream's own thread (MMCSS "Pro Audio"), which also runs the callback.
//
// Every mode waits on Windows' own event, as the earlier Faider's streams did (not a timer: a
// sleep can last a whole 15.6 ms scheduler tick, longer than a capture buffer has room for).
// Render is given one device period at a time and keeps two queued, so a late block still has
// one period of sound in hand. Loopback is also drained once a period with no event, since
// Windows signals it only while something plays.

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>

namespace faider::windows {

class WasapiStream {
public:
    enum class Mode { Render, Capture, Loopback, App };
    struct Format {
        double rate = 0.0;
        uint32_t channels = 0;
        uint32_t bufferFrames = 0;  // the most one callback may be given
        uint32_t periodFrames = 0;  // what one callback usually is (render: always)
    };
    // Render: fill `interleaved` (frames x channels). Capture/loopback/app: read it.
    using Callback = std::function<void(float* interleaved, uint32_t frames, uint32_t channels)>;

    WasapiStream() = default;
    ~WasapiStream() { close(); }
    WasapiStream(const WasapiStream&) = delete;
    WasapiStream& operator=(const WasapiStream&) = delete;

    // Opens the endpoint (deviceId empty: Windows' default for the mode) and reports its format.
    // The stream doesn't run until start().
    bool open(const std::string& deviceId, Mode mode, Callback callback, std::string& error);
    // One app's sound and its child processes' (48 kHz stereo).
    bool openApp(uint32_t processId, Callback callback, std::string& error);
    const Format& format() const { return format_; }
    void start();
    void close();

    // The device went away while running (unplugged, disabled, the app's session closed).
    bool lost() const { return lost_.load(); }
    uint64_t callbacks() const { return callbacks_.load(); }
    uint64_t frames() const { return frames_.load(); }

private:
    bool openStream(const std::string& deviceId, uint32_t processId, Mode mode, Callback callback, std::string& error);
    void run(std::string deviceId, uint32_t processId, Mode mode);

    Callback callback_;
    Format format_;
    std::thread thread_;
    std::atomic<int> state_{0};  // 0 opening, 1 open (waiting), 2 failed, 3 running
    std::atomic<bool> stop_{false}, go_{false}, lost_{false};
    std::string error_;
    std::atomic<uint64_t> callbacks_{0}, frames_{0};
};

}  // namespace faider::windows
