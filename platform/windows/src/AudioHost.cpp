#include "faider/windows/AudioHost.h"

#include "faider/engine/DriftFifo.h"
#include "faider/windows/WindowsDevices.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <vector>

namespace faider::windows {

using engine::DriftFifo;

namespace {
constexpr uint32_t kMaxChannels = graph::kMaxChannels;

// Planar scratch for one side of a port.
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

// How a device was asked for, to find it again (its id, or its name if the id changed).
devices::DeviceKey keyFor(const std::string& id, devices::Flow flow) {
    WindowsDevices backend;
    devices::DeviceKey key{id, {}, flow};
    std::string wanted = id;
    if (wanted.empty()) {  // the default: remember which one it is now
        for (const auto& d : backend.list())
            if (d.flow == flow && d.present) {
                auto s = backend.state(d.id);
                if (s && s->defaultFor[0]) wanted = d.id;
            }
        key.id = wanted;
    }
    for (const auto& d : backend.list())
        if (d.id == wanted) key.name = d.name;
    return key;
}

std::optional<std::string> presentId(const devices::DeviceKey& key) {
    WindowsDevices backend;
    devices::DeviceControl control(backend);
    auto d = control.resolve(key);
    return d ? std::optional<std::string>(d->id) : std::nullopt;
}
}  // namespace

// The master device's own output: written straight into its render buffer during the block.
class AudioHost::MasterOutput : public engine::OutputPort {
public:
    explicit MasterOutput(uint32_t channels) : channels_(channels) {}

    void begin(float* interleaved, uint32_t frames, uint32_t deviceChannels) noexcept {
        buffer_ = interleaved;
        frames_ = frames;
        deviceChannels_ = deviceChannels;
        std::fill_n(interleaved, static_cast<size_t>(frames) * deviceChannels, 0.0f);
    }
    void end() noexcept { buffer_ = nullptr; }

    // (The engine gives the block whole: its maxFrames is the device's buffer.) Several Output
    // nodes on the master add up.
    void write(const float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
        if (!buffer_) return;  // on the built-in clock while the device is gone
        frames = std::min(frames, frames_);
        for (uint32_t i = 0; i < frames; ++i)
            for (uint32_t d = 0; d < deviceChannels_; ++d)
                buffer_[i * deviceChannels_ + d] += numChannels == 1 ? ch[0][i] : d < numChannels ? ch[d][i] : 0.0f;
    }

private:
    uint32_t channels_;
    float* buffer_ = nullptr;
    uint32_t frames_ = 0, deviceChannels_ = 0;
};

// Engine -> a device on its own clock. The engine pushes; the device's render thread pulls.
class AudioHost::DeviceOutput : public engine::OutputPort {
public:
    DeviceOutput(uint32_t channels, double engineRate, uint32_t engineBlock, const WasapiStream::Format& device)
        : channels_(channels) {
        fifo.prepare(channels, engineRate, device.rate, engineBlock, device.bufferFrames);
        scratch_.size(channels, device.bufferFrames);
        format = device;
    }
    ~DeviceOutput() override { stream.close(); }

    void write(const float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
        fifo.push(ch, std::min(numChannels, channels_), frames);
    }
    void render(float* interleaved, uint32_t frames, uint32_t deviceChannels) noexcept {
        frames = std::min(frames, scratch_.frames);
        fifo.pull(scratch_.ptrs.data(), channels_, frames);
        for (uint32_t i = 0; i < frames; ++i)
            for (uint32_t d = 0; d < deviceChannels; ++d)
                interleaved[i * deviceChannels + d] = channels_ == 1 ? scratch_.ptrs[0][i] : d < channels_ ? scratch_.ptrs[d][i] : 0.0f;
    }
    bool reopen(const std::string& id, std::string& error) {
        DeviceOutput* self = this;
        if (!stream.open(id, WasapiStream::Mode::Render, [self](float* b, uint32_t f, uint32_t c) { self->render(b, f, c); }, error))
            return false;
        if (stream.format().rate != format.rate || stream.format().bufferFrames > scratch_.frames) {
            stream.close();  // a different format: the owner has to open a new port
            error = "the device came back with another format";
            return false;
        }
        stream.start();
        return true;
    }

    DriftFifo fifo;
    WasapiStream stream;
    WasapiStream::Format format;
    devices::DeviceKey key;

private:
    uint32_t channels_;
    Planar scratch_;
};

// A device (or an app) on its own clock -> the engine.
class AudioHost::DeviceInput : public engine::SourcePort {
public:
    DeviceInput(uint32_t channels, double engineRate, uint32_t engineBlock, const WasapiStream::Format& device)
        : channels_(channels) {
        fifo.prepare(channels, device.rate, engineRate, device.bufferFrames, engineBlock);
        scratch_.size(channels, device.bufferFrames);
        format = device;
    }
    ~DeviceInput() override { stream.close(); }

    void read(float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override { fifo.pull(ch, numChannels, frames); }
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
    bool reopen(const std::string& id, std::string& error) {
        DeviceInput* self = this;
        auto callback = [self](float* b, uint32_t f, uint32_t c) { self->capture(b, f, c); };
        const bool ok = processId ? stream.openApp(processId, callback, error) : stream.open(id, mode, callback, error);
        if (!ok) return false;
        if (stream.format().rate != format.rate || stream.format().bufferFrames > scratch_.frames) {
            stream.close();
            error = "the device came back with another format";
            return false;
        }
        stream.start();
        return true;
    }

    DriftFifo fifo;
    WasapiStream stream;
    WasapiStream::Format format;
    devices::DeviceKey key;
    WasapiStream::Mode mode = WasapiStream::Mode::Capture;
    uint32_t processId = 0;  // an app capture

private:
    uint32_t channels_;
    Planar scratch_;
};

// ASIO: this block's channels, set by the buffer switch before the engine runs.
struct AudioHost::AsioFrame {
    const float* const* in = nullptr;
    float* const* out = nullptr;
    uint32_t inputs = 0, outputs = 0, frames = 0;
};

class AudioHost::AsioPorts {
public:
    class Input : public engine::SourcePort {
    public:
        Input(std::shared_ptr<AsioFrame> f, uint32_t first) : frame_(std::move(f)), first_(first) {}
        void read(float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
            const AsioFrame& f = *frame_;
            if (!f.in) return;
            for (uint32_t c = 0; c < numChannels && first_ + c < f.inputs; ++c)
                std::copy_n(f.in[first_ + c], std::min(frames, f.frames), ch[c]);
        }

    private:
        std::shared_ptr<AsioFrame> frame_;
        uint32_t first_;
    };
    class Output : public engine::OutputPort {
    public:
        Output(std::shared_ptr<AsioFrame> f, uint32_t first) : frame_(std::move(f)), first_(first) {}
        void write(const float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
            const AsioFrame& f = *frame_;
            if (!f.out) return;
            for (uint32_t c = 0; c < numChannels && first_ + c < f.outputs; ++c)
                for (uint32_t i = 0; i < std::min(frames, f.frames); ++i) f.out[first_ + c][i] += ch[c][i];
        }

    private:
        std::shared_ptr<AsioFrame> frame_;
        uint32_t first_;
    };
};

void AudioHost::runEngine(uint32_t frames) noexcept {
    engine_->process(frames);
    ++blocks_;
}

bool AudioHost::openMaster(std::string& error) {
    auto callback = [this](float* interleaved, uint32_t frames, uint32_t channels) {
        master_->begin(interleaved, frames, channels);
        runEngine(frames);
        master_->end();
    };
    return masterStream_.open(masterId_, WasapiStream::Mode::Render, callback, error);
}

bool AudioHost::start(const std::string& masterId, std::string& error) {
    stop();
    masterId_ = masterId;
    masterKey_ = keyFor(masterId, devices::Flow::Render);
    if (!openMaster(error)) return false;
    const auto& f = masterStream_.format();
    masterChannels_ = std::min(f.channels, kMaxChannels);
    engine_ = std::make_unique<engine::Engine>(f.rate, f.bufferFrames);
    master_ = std::make_shared<MasterOutput>(masterChannels_);
    clockRate_ = f.rate;
    clockBlock_ = std::max(1u, static_cast<uint32_t>(f.rate / 100));  // 10 ms, should the clock take over
    clock_ = Clock::Device;
    masterStream_.start();
    return true;
}

bool AudioHost::startBuiltIn(double rate, uint32_t block, std::string& error) {
    stop();
    if (!(rate >= 8000.0 && rate <= 384000.0) || block == 0) {
        error = "rate or block size out of range";
        return false;
    }
    engine_ = std::make_unique<engine::Engine>(rate, block);
    clockRate_ = rate;
    clockBlock_ = block;
    clock_ = Clock::BuiltIn;
    startClockThread();
    return true;
}

bool AudioHost::startAsio(const std::string& driverName, std::string& error, uint32_t bufferFrames) {
    stop();
    if (!asio_.open(driverName, error, bufferFrames)) return false;
    asioDriver_ = driverName;
    engine_ = std::make_unique<engine::Engine>(asio_.sampleRate(), asio_.bufferFrames());
    asioFrame_ = std::make_shared<AsioFrame>();
    auto frame = asioFrame_;
    auto callback = [this, frame](const float* const* in, uint32_t ni, float* const* out, uint32_t no, uint32_t frames) {
        *frame = {in, out, ni, no, frames};
        runEngine(frames);
        frame->in = nullptr;
        frame->out = nullptr;
    };
    clock_ = Clock::Asio;
    if (!asio_.start(callback, error)) {
        stop();
        return false;
    }
    return true;
}

void AudioHost::startClockThread() {
    clockStop_ = false;
    clockThread_ = std::thread([this] {
        // A high-resolution waitable timer (Windows 10 1803+), else an ordinary one.
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!timer) timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
        using clock = std::chrono::steady_clock;
        const auto period = std::chrono::duration<double>(clockBlock_ / clockRate_);
        auto next = clock::now();
        while (!clockStop_.load()) {
            const auto now = clock::now();
            if (now < next) {
                LARGE_INTEGER due;
                due.QuadPart = -std::max<LONGLONG>(1, std::chrono::duration_cast<std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>>(next - now).count());
                SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
                WaitForSingleObject(timer, 100);
                continue;
            }
            runEngine(clockBlock_);
            next += std::chrono::duration_cast<clock::duration>(period);
            if (clock::now() - next > period * 8) next = clock::now();  // far behind (a stall): don't race to catch up
        }
        if (timer) CloseHandle(timer);
    });
}

void AudioHost::stopClockThread() {
    clockStop_ = true;
    if (clockThread_.joinable()) clockThread_.join();
}

void AudioHost::stop() {
    masterStream_.close();
    stopClockThread();
    asio_.close();
    if (engine_) engine_->collectStopped();
    master_.reset();
    asioFrame_.reset();
    engine_.reset();
    clock_ = Clock::None;
    inputs_.clear();
    outputs_.clear();
}

std::shared_ptr<engine::OutputPort> AudioHost::masterOutput() const { return master_; }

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
    port->mode = mode;
    port->key = keyFor(deviceId, loopback ? devices::Flow::Render : devices::Flow::Capture);
    if (!port->reopen(port->key.id.empty() ? deviceId : port->key.id, error)) return nullptr;
    inputs_.push_back(port);
    return port;
}

std::shared_ptr<engine::SourcePort> AudioHost::openApp(uint32_t processId, std::string& error) {
    if (!engine_) {
        error = "the host isn't running";
        return nullptr;
    }
    WasapiStream probe;
    if (!probe.openApp(processId, [](float*, uint32_t, uint32_t) {}, error)) return nullptr;
    const auto format = probe.format();
    probe.close();
    auto port = std::make_shared<DeviceInput>(2, engine_->sampleRate(), engine_->maxFrames(), format);
    port->mode = WasapiStream::Mode::App;
    port->processId = processId;
    if (!port->reopen({}, error)) return nullptr;
    inputs_.push_back(port);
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
    port->key = keyFor(deviceId, devices::Flow::Render);
    if (!port->reopen(port->key.id.empty() ? deviceId : port->key.id, error)) return nullptr;
    outputs_.push_back(port);
    return port;
}

std::shared_ptr<engine::SourcePort> AudioHost::asioInput(uint32_t first, uint32_t channels, std::string& error) {
    if (clock_ != Clock::Asio || !asioFrame_) {
        error = "ASIO isn't running";
        return nullptr;
    }
    if (channels == 0 || first + channels > asio_.inputs()) {
        error = "the driver hasn't those inputs";
        return nullptr;
    }
    return std::make_shared<AsioPorts::Input>(asioFrame_, first);
}

std::shared_ptr<engine::OutputPort> AudioHost::asioOutput(uint32_t first, uint32_t channels, std::string& error) {
    if (clock_ != Clock::Asio || !asioFrame_) {
        error = "ASIO isn't running";
        return nullptr;
    }
    if (channels == 0 || first + channels > asio_.outputs()) {
        error = "the driver hasn't those outputs";
        return nullptr;
    }
    return std::make_shared<AsioPorts::Output>(asioFrame_, first);
}

void AudioHost::fallBackToBuiltIn() {
    if (clock_ != Clock::Device) return;
    masterStream_.close();  // its thread has stopped calling the engine once this returns
    clock_ = Clock::BuiltIn;
    startClockThread();
}

bool AudioHost::tryMaster(const std::string& id) {
    // (the caller has stopped whatever ran the engine)
    std::string error;
    const std::string previous = masterId_;
    masterId_ = id;
    if (openMaster(error) && masterStream_.format().rate == clockRate_ && masterStream_.format().bufferFrames <= engine_->maxFrames()) {
        clock_ = Clock::Device;
        masterStream_.start();
        return true;
    }
    masterStream_.close();
    masterId_ = previous;
    return false;
}

bool AudioHost::handOver() {
    if (!engine_ || !master_ || clock_ == Clock::Asio) return false;
    WindowsDevices backend;
    std::vector<std::string> candidates;
    std::string present;
    for (const auto& d : backend.list()) {
        if (d.flow != devices::Flow::Render || !d.present) continue;
        present += d.id + ";";
        if (d.id == masterKey_.id || (masterKey_.id.empty() && d.name == masterKey_.name)) continue;  // (the master itself)
        const auto s = backend.state(d.id);
        if (s && s->defaultFor[0]) candidates.insert(candidates.begin(), d.id);
        else candidates.push_back(d.id);
    }
    if (present != presentSeen_) refused_.clear();  // devices changed: worth trying again
    presentSeen_ = present;
    const bool wasDevice = clock_ == Clock::Device;
    for (const auto& id : candidates) {
        if (std::find(refused_.begin(), refused_.end(), id) != refused_.end()) continue;
        if (wasDevice) masterStream_.close();
        else stopClockThread();
        if (tryMaster(id)) {
            standIn_ = true;
            return true;
        }
        refused_.push_back(id);  // another rate, or a bigger buffer: not now
        if (wasDevice) {
            std::string error;
            if (openMaster(error)) masterStream_.start();  // (what ran before, as it was)
        } else {
            startClockThread();
        }
    }
    return false;
}

size_t AudioHost::maintain() {
    size_t changed = 0;
    if (engine_) engine_->collect();

    // The master: gone -> a stand-in playback device, else the built-in clock; back -> the master
    // again.
    if (clock_ == Clock::Device && masterStream_.lost()) {
        if (standIn_) refused_.push_back(masterId_);  // (the stand-in went too)
        standIn_ = false;
        fallBackToBuiltIn();  // (at once, so nothing stops while a stand-in is looked for)
        handOver();
        ++changed;
    } else if (master_ && (clock_ == Clock::BuiltIn || handedOver())) {
        if (auto id = presentId(masterKey_)) {
            if (clock_ == Clock::BuiltIn) stopClockThread();
            else masterStream_.close();
            const std::string standIn = masterId_;
            if (tryMaster(*id)) {
                standIn_ = false;
                ++changed;
            } else if (clock_ == Clock::BuiltIn) {
                startClockThread();  // not usable yet (or changed format): stay on the clock
            } else if (!tryMaster(standIn)) {
                standIn_ = false;
                fallBackToBuiltIn();
                ++changed;
            }
        } else if (clock_ == Clock::BuiltIn && handOver()) {
            ++changed;  // a playback device plugged in since takes over from the built-in clock
        }
    }

    // Other devices: reopen the ones that went away, once they're back.
    std::erase_if(inputs_, [](const auto& w) { return w.expired(); });
    std::erase_if(outputs_, [](const auto& w) { return w.expired(); });
    for (auto& w : inputs_)
        if (auto port = w.lock(); port && port->stream.lost()) {
            std::string error;
            if (port->processId) changed += port->reopen({}, error) ? 1 : 0;
            else if (auto id = presentId(port->key)) changed += port->reopen(*id, error) ? 1 : 0;
        }
    for (auto& w : outputs_)
        if (auto port = w.lock(); port && port->stream.lost())
            if (auto id = presentId(port->key)) {
                std::string error;
                changed += port->reopen(*id, error) ? 1 : 0;
            }
    return changed;
}

AudioHost::Health AudioHost::health(const engine::SourcePort& port) {
    const auto* p = dynamic_cast<const DeviceInput*>(&port);
    if (!p) return {};
    return {p->fifo.underruns(), p->fifo.overruns(), p->fifo.resyncs(), p->fifo.correctionPpm(), p->stream.frames(), p->stream.lost()};
}

AudioHost::Health AudioHost::health(const engine::OutputPort& port) {
    const auto* p = dynamic_cast<const DeviceOutput*>(&port);
    if (!p) return {};
    return {p->fifo.underruns(), p->fifo.overruns(), p->fifo.resyncs(), p->fifo.correctionPpm(), p->stream.frames(), p->stream.lost()};
}

}  // namespace faider::windows
