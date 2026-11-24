#include "faider/windows/AudioHost.h"

#include "faider/engine/DriftFifo.h"

#include <algorithm>
#include <array>
#include <vector>

namespace faider::windows {

using engine::DriftFifo;

namespace {
constexpr uint32_t kMaxChannels = graph::kMaxChannels;

// Planar scratch for one side of a port, `frames` long.
struct Planar {
    std::vector<float> data;
    std::array<float*, kMaxChannels> ptrs{};
    uint32_t frames = 0;
    void size(uint32_t channels, uint32_t f) {
        frames = f;
        data.assign(static_cast<size_t>(channels) * f, 0.0f);
        for (uint32_t c = 0; c < channels; ++c) ptrs[c] = data.data() + static_cast<size_t>(c) * f;
    }
};
}  // namespace

// Engine -> device. The engine pushes (its clock); the device's render thread pulls (its clock).
class AudioHost::DeviceOutput : public engine::OutputPort {
public:
    DeviceOutput(uint32_t channels, double engineRate, uint32_t engineBlock, const WasapiStream::Format& device)
        : channels_(channels) {
        fifo.prepare(channels, engineRate, device.rate, engineBlock, device.bufferFrames);
        scratch_.size(channels, device.bufferFrames);
    }
    ~DeviceOutput() override { stream.close(); }

    void write(const float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
        fifo.push(ch, std::min(numChannels, channels_), frames);
    }

    // The device's render thread.
    void render(float* interleaved, uint32_t frames, uint32_t deviceChannels) noexcept {
        frames = std::min(frames, scratch_.frames);
        fifo.pull(scratch_.ptrs.data(), channels_, frames);
        for (uint32_t i = 0; i < frames; ++i)
            for (uint32_t d = 0; d < deviceChannels; ++d)
                // A mono node plays on every speaker; otherwise channel to channel, the rest silent.
                interleaved[i * deviceChannels + d] = channels_ == 1 ? scratch_.ptrs[0][i]
                                                    : d < channels_  ? scratch_.ptrs[d][i]
                                                                     : 0.0f;
    }

    DriftFifo fifo;
    WasapiStream stream;  // unused for the master (the host owns its stream)

private:
    uint32_t channels_;
    Planar scratch_;
};

// Device -> engine. The device's capture thread pushes; the engine pulls.
class AudioHost::DeviceInput : public engine::SourcePort {
public:
    DeviceInput(uint32_t channels, double engineRate, uint32_t engineBlock, const WasapiStream::Format& device)
        : channels_(channels) {
        fifo.prepare(channels, device.rate, engineRate, device.bufferFrames, engineBlock);
        scratch_.size(channels, device.bufferFrames);
    }
    ~DeviceInput() override { stream.close(); }

    void read(float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override { fifo.pull(ch, numChannels, frames); }

    // The device's capture thread.
    void capture(const float* interleaved, uint32_t frames, uint32_t deviceChannels) noexcept {
        frames = std::min(frames, scratch_.frames);
        for (uint32_t c = 0; c < channels_; ++c)
            for (uint32_t i = 0; i < frames; ++i) {
                if (channels_ == 1 && deviceChannels > 1) {  // a mono node: the device's channels averaged
                    float sum = 0.0f;
                    for (uint32_t d = 0; d < deviceChannels; ++d) sum += interleaved[i * deviceChannels + d];
                    scratch_.ptrs[0][i] = sum / static_cast<float>(deviceChannels);
                } else {
                    scratch_.ptrs[c][i] = c < deviceChannels ? interleaved[i * deviceChannels + c] : 0.0f;
                }
            }
        fifo.push(scratch_.ptrs.data(), channels_, frames);
    }

    DriftFifo fifo;
    WasapiStream stream;

private:
    uint32_t channels_;
    Planar scratch_;
};

bool AudioHost::start(const std::string& masterId, std::string& error) {
    stop();
    // The master's callback runs the engine, then plays what the engine gave the master output.
    auto callback = [this](float* interleaved, uint32_t frames, uint32_t channels) {
        engine_->process(frames);
        master_->render(interleaved, frames, channels);
    };
    if (!masterStream_.open(masterId, WasapiStream::Mode::Render, callback, error)) return false;
    const auto& f = masterStream_.format();
    engine_ = std::make_unique<engine::Engine>(f.rate, f.bufferFrames);
    master_ = std::make_shared<DeviceOutput>(std::min(f.channels, kMaxChannels), f.rate, f.bufferFrames, f);
    masterStream_.start();
    return true;
}

std::shared_ptr<engine::OutputPort> AudioHost::masterOutput() const { return master_; }

void AudioHost::stop() {
    masterStream_.close();
    if (engine_) engine_->collectStopped();
    master_.reset();
    engine_.reset();
}

std::shared_ptr<engine::SourcePort> AudioHost::openInput(const std::string& deviceId, bool loopback, uint32_t channels,
                                                         std::string& error) {
    if (!engine_) {
        error = "the host isn't running";
        return nullptr;
    }
    channels = std::clamp(channels, 1u, kMaxChannels);
    const auto mode = loopback ? WasapiStream::Mode::Loopback : WasapiStream::Mode::Capture;
    // Open once to learn the format the port is built for, then again with the port in place
    // (opening doesn't start the device; start() does).
    WasapiStream probe;
    if (!probe.open(deviceId, mode, [](float*, uint32_t, uint32_t) {}, error)) return nullptr;
    const auto format = probe.format();
    probe.close();
    auto port = std::make_shared<DeviceInput>(channels, engine_->sampleRate(), engine_->maxFrames(), format);
    DeviceInput* target = port.get();
    if (!port->stream.open(deviceId, mode,
                           [target](float* interleaved, uint32_t frames, uint32_t deviceChannels) {
                               target->capture(interleaved, frames, deviceChannels);
                           },
                           error))
        return nullptr;
    port->stream.start();
    return port;
}

std::shared_ptr<engine::OutputPort> AudioHost::openOutput(const std::string& deviceId, uint32_t channels, std::string& error) {
    if (!engine_) {
        error = "the host isn't running";
        return nullptr;
    }
    channels = std::clamp(channels, 1u, kMaxChannels);
    WasapiStream probe;
    if (!probe.open(deviceId, WasapiStream::Mode::Render, [](float*, uint32_t, uint32_t) {}, error)) return nullptr;
    const auto format = probe.format();
    probe.close();
    auto port = std::make_shared<DeviceOutput>(channels, engine_->sampleRate(), engine_->maxFrames(), format);
    DeviceOutput* target = port.get();
    if (!port->stream.open(deviceId, WasapiStream::Mode::Render,
                           [target](float* interleaved, uint32_t frames, uint32_t deviceChannels) {
                               target->render(interleaved, frames, deviceChannels);
                           },
                           error))
        return nullptr;
    port->stream.start();
    return port;
}

AudioHost::Health AudioHost::health(const engine::SourcePort& port) {
    const auto* p = dynamic_cast<const DeviceInput*>(&port);
    if (!p) return {};
    return {p->fifo.underruns(), p->fifo.overruns(), p->fifo.resyncs(), p->fifo.correctionPpm(), p->stream.frames()};
}

AudioHost::Health AudioHost::health(const engine::OutputPort& port) {
    const auto* p = dynamic_cast<const DeviceOutput*>(&port);
    if (!p) return {};
    return {p->fifo.underruns(), p->fifo.overruns(), p->fifo.resyncs(), p->fifo.correctionPpm(), p->stream.frames()};
}

}  // namespace faider::windows
