// The engine on this machine's real default playback device, for 2 seconds. Nothing audible
// changes: the engine plays silence (Windows mixes it with whatever else is playing), and the
// loopback input (what that device is playing) only goes to a counter here, never back out. No
// microphone is opened. A machine without a playback device skips.

#include "Check.h"
#include "faider/windows/AudioHost.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>

using namespace faider;
using graph::AddNode;
using graph::Connect;
using graph::Node;
using graph::NodeId;
using graph::NodeKind;

namespace {

struct Counter : engine::OutputPort {
    std::atomic<uint64_t> frames{0};
    std::atomic<bool> finite{true};
    void write(const float* const* ch, uint32_t channels, uint32_t n) noexcept override {
        for (uint32_t c = 0; c < channels; ++c)
            for (uint32_t i = 0; i < n; ++i)
                if (!std::isfinite(ch[c][i])) finite = false;
        frames += n;
    }
};

Node node(uint32_t id, NodeKind kind, uint32_t channels = 2) { return Node{NodeId{id}, kind, "n" + std::to_string(id), channels, 0, {}}; }

}  // namespace

int main() {
    windows::AudioHost host;
    std::string error;
    if (!host.start("", error)) {
        std::printf("no default playback device (%s): skipped\n", error.c_str());
        return finish("AudioHostTest");
    }
    const auto& f = host.masterFormat();
    std::printf("master: %.0f Hz, %u channels, buffer %u frames\n", f.rate, f.channels, f.bufferFrames);
    CHECK(f.rate >= 8000.0 && f.channels >= 1 && f.bufferFrames > 0);

    auto& e = host.engine();
    // Silence -> channel -> the master. Loopback of the master -> channel -> a counter.
    CHECK(!e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)}, AddNode{node(30, NodeKind::Output)},
                    Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{10}, NodeId{30}}, AddNode{node(2, NodeKind::Source)},
                    AddNode{node(11, NodeKind::Channel)}, AddNode{node(31, NodeKind::Output)}, Connect{NodeId{2}, NodeId{11}},
                    Connect{NodeId{11}, NodeId{31}}}));
    CHECK(e.attachOutput(NodeId{30}, host.masterOutput()) == engine::EngineError::None);
    auto loop = host.openInput("", true, 2, error);
    CHECK(loop != nullptr);
    if (!loop) std::printf("loopback: %s\n", error.c_str());
    if (loop) CHECK(e.attachSource(NodeId{2}, loop) == engine::EngineError::None);
    auto counter = std::make_shared<Counter>();
    CHECK(e.attachOutput(NodeId{31}, counter) == engine::EngineError::None);

    const auto started = std::chrono::steady_clock::now();
    const uint64_t blocksBefore = host.blocks();
    for (int i = 0; i < 20; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        e.collect();
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    const double rate = counter->frames.load() / seconds;
    std::printf("engine ran %llu blocks, %.0f frames/s (device rate %.0f)\n",
                static_cast<unsigned long long>(host.blocks() - blocksBefore), rate, f.rate);
    CHECK(host.blocks() > blocksBefore);
    CHECK(std::fabs(rate - f.rate) < f.rate * 0.05);  // the engine keeps the master's time
    CHECK(counter->finite.load());

    if (loop) {
        const auto h = windows::AudioHost::health(*loop);
        std::printf("loopback: %llu device frames, %u underruns, %u overruns, %.1f ppm\n",
                    static_cast<unsigned long long>(h.deviceFrames), h.underruns, h.overruns, h.correctionPpm);
        CHECK(h.deviceFrames > 0);
        CHECK(h.overruns == 0);
    }
    const auto m = windows::AudioHost::health(*host.masterOutput());
    std::printf("master fifo: %u underruns, %u overruns\n", m.underruns, m.overruns);
    CHECK(m.overruns == 0);

    host.stop();
    CHECK(!host.running());
    return finish("AudioHostTest");
}
