#pragma once

// An ASIO driver (Steinberg ASIO SDK; built only when the SDK is present, FAIDER_HAS_ASIO). One
// open at a time (ASIO's callbacks carry no context). The driver's thread runs the callback with
// every input and output channel as float, converted from and to the driver's sample types.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace faider::windows {

struct AsioDriverInfo {
    std::string name;   // as registered: "Focusrite USB ASIO"
    std::string clsid;
};

// Installed drivers (the registry, HKLM\SOFTWARE\ASIO). Works without the SDK.
std::vector<AsioDriverInfo> asioDrivers();

// The driver drives this Windows adapter: every distinctive word of the driver's name is in the
// adapter's, so "Focusrite USB ASIO" matches "Focusrite USB Audio" but not "Focusrite Thunderbolt".
bool asioMatchesAdapter(const std::string& driverName, const std::string& adapter);

// Where a Windows endpoint of that adapter starts among the driver's channels: from the first
// number in its name ("Analogue 3 + 4" -> 2), else 0.
uint32_t asioFirstChannel(const std::string& endpointName);

class AsioDevice {
public:
    using Callback = std::function<void(const float* const* inputs, uint32_t numInputs, float* const* outputs,
                                        uint32_t numOutputs, uint32_t frames)>;

    ~AsioDevice() { close(); }

    static bool available();  // built with the SDK

    // Loads and initialises the driver; buffers at `bufferFrames` if the driver takes it (else, or
    // 0, its preferred size), at its current rate.
    bool open(const std::string& driverName, std::string& error, uint32_t bufferFrames = 0);
    bool start(Callback callback, std::string& error);
    void close();

    double sampleRate() const { return rate_; }
    uint32_t bufferFrames() const { return frames_; }
    uint32_t inputs() const { return inputs_; }
    uint32_t outputs() const { return outputs_; }
    uint64_t callbacks() const;
    // The buffer sizes the open driver takes (its smallest to largest, by its step), and its own
    // preferred one.
    std::vector<uint32_t> bufferSizes() const { return sizes_; }
    uint32_t preferredFrames() const { return preferred_; }
    // The driver's own settings window (its control panel): what it is set to (buffer, clock
    // source, inputs) is the driver's; it may ask to be reopened after (resetRequested).
    bool controlPanel();
    bool resetRequested() const;  // the driver asked to be reopened (its settings changed)

private:
    double rate_ = 0.0;
    uint32_t frames_ = 0, inputs_ = 0, outputs_ = 0, preferred_ = 0;
    std::vector<uint32_t> sizes_;
    bool open_ = false, running_ = false;
};

}  // namespace faider::windows
