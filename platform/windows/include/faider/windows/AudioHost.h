#pragma once

// Runs the engine on real devices. One device is the master clock: its render thread runs the
// engine a block at a time. Every device, the master too, is reached through a DriftFifo, so any
// number of devices on their own clocks (and rates) stay in step with the engine.
//
// Control thread: start / stop / openInput / openOutput. The ports go to the engine
// (attachSource / attachOutput); a port closes its device when the last reference to it goes.

#include "faider/engine/Engine.h"
#include "faider/windows/WasapiStream.h"

#include <memory>
#include <string>

namespace faider::windows {

class AudioHost {
public:
    ~AudioHost() { stop(); }

    // masterId empty: Windows' default playback device. The engine runs at its rate.
    bool start(const std::string& masterId, std::string& error);
    void stop();
    bool running() const { return engine_ != nullptr; }

    engine::Engine& engine() { return *engine_; }
    // The master device as an output (its channels).
    std::shared_ptr<engine::OutputPort> masterOutput() const;
    const WasapiStream::Format& masterFormat() const { return masterStream_.format(); }
    uint64_t blocks() const { return masterStream_.callbacks(); }

    // A device's input (loopback: what a playback device is playing) as a source of `channels`.
    std::shared_ptr<engine::SourcePort> openInput(const std::string& deviceId, bool loopback, uint32_t channels,
                                                  std::string& error);
    // Another playback device as an output of `channels`.
    std::shared_ptr<engine::OutputPort> openOutput(const std::string& deviceId, uint32_t channels, std::string& error);

    // Port diagnostics.
    struct Health {
        uint32_t underruns = 0, overruns = 0, resyncs = 0;
        double correctionPpm = 0.0;
        uint64_t deviceFrames = 0;
    };
    static Health health(const engine::SourcePort& port);
    static Health health(const engine::OutputPort& port);

private:
    class DeviceOutput;
    class DeviceInput;

    std::unique_ptr<engine::Engine> engine_;
    WasapiStream masterStream_;
    std::shared_ptr<DeviceOutput> master_;
};

}  // namespace faider::windows
