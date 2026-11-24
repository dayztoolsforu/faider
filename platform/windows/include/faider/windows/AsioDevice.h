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

class AsioDevice {
public:
    using Callback = std::function<void(const float* const* inputs, uint32_t numInputs, float* const* outputs,
                                        uint32_t numOutputs, uint32_t frames)>;

    ~AsioDevice() { close(); }

    static bool available();  // built with the SDK

    // Loads and initialises the driver; buffers at its preferred size and current rate.
    bool open(const std::string& driverName, std::string& error);
    bool start(Callback callback, std::string& error);
    void close();

    double sampleRate() const { return rate_; }
    uint32_t bufferFrames() const { return frames_; }
    uint32_t inputs() const { return inputs_; }
    uint32_t outputs() const { return outputs_; }
    uint64_t callbacks() const;
    bool resetRequested() const;  // the driver asked to be reopened (its settings changed)

private:
    double rate_ = 0.0;
    uint32_t frames_ = 0, inputs_ = 0, outputs_ = 0;
    bool open_ = false, running_ = false;
};

}  // namespace faider::windows
