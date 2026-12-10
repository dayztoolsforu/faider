// The engine on this machine's real devices. Nothing audible changes and no microphone opens:
//   - the default playback device plays silence (Windows mixes it with whatever else is playing);
//   - its loopback (what it's playing) and an app capture of this test's own (silent) process only
//     go to counters here, never back out;
//   - ASIO drivers are only listed, unless FAIDER_TEST_ASIO=1 (opening one can change the
//     interface's rate or buffer under whatever else is using it).
// A machine without a playback device skips the device parts.

#include "Check.h"
#include "faider/windows/AppCapture.h"
#include "faider/windows/AsioDevice.h"
#include "faider/windows/AudioHost.h"
#include "faider/windows/Binder.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <thread>
#include <vector>

#define NOMINMAX
#include <windows.h>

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

void wait(windows::AudioHost& host, int ms) {
    for (int i = 0; i < ms / 50; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        host.engine().collect();
    }
}

// Source (silence) -> channel -> counter, so the engine's pace can be measured.
std::shared_ptr<Counter> countFrames(windows::AudioHost& host) {
    auto& e = host.engine();
    e.apply({AddNode{node(90, NodeKind::Source)}, AddNode{node(91, NodeKind::Channel)}, AddNode{node(92, NodeKind::Output)},
             Connect{NodeId{90}, NodeId{91}}, Connect{NodeId{91}, NodeId{92}}});
    auto counter = std::make_shared<Counter>();
    e.attachOutput(NodeId{92}, counter);
    return counter;
}

double pace(windows::AudioHost& host, Counter& counter, int ms) {
    const uint64_t before = counter.frames.load();
    const auto start = std::chrono::steady_clock::now();
    wait(host, ms);
    return (counter.frames.load() - before) / std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

void builtInClock() {
    windows::AudioHost host;
    std::string error;
    CHECK(host.startBuiltIn(48000.0, 480, error));
    CHECK(host.clock() == windows::AudioHost::Clock::BuiltIn);
    CHECK(host.masterOutput() == nullptr);
    auto counter = countFrames(host);
    const double rate = pace(host, *counter, 1000);
    std::printf("built-in clock: %.0f frames/s\n", rate);
    CHECK(std::fabs(rate - 48000.0) < 48000.0 * 0.03);
    CHECK(!host.startBuiltIn(1.0, 480, error));
}

void deviceClock() {
    windows::AudioHost host;
    std::string error;
    if (!host.start("", error)) {
        std::printf("no default playback device (%s): skipped\n", error.c_str());
        return;
    }
    CHECK(host.clock() == windows::AudioHost::Clock::Device);
    auto& e = host.engine();
    std::printf("master: %.0f Hz, %u channels, buffer %u frames\n", e.sampleRate(), host.masterChannels(), e.maxFrames());

    // Silence -> the master (direct). Loopback of the master -> a counter.
    CHECK(!e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)}, AddNode{node(30, NodeKind::Output)},
                    Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{10}, NodeId{30}}, AddNode{node(2, NodeKind::Source)},
                    AddNode{node(11, NodeKind::Channel)}, AddNode{node(31, NodeKind::Output)}, Connect{NodeId{2}, NodeId{11}},
                    Connect{NodeId{11}, NodeId{31}}}));
    CHECK(e.attachOutput(NodeId{30}, host.masterOutput()) == engine::EngineError::None);
    auto loop = host.openInput("", true, 2, error);
    CHECK(loop != nullptr);
    if (loop) CHECK(e.attachSource(NodeId{2}, loop) == engine::EngineError::None);
    auto counter = std::make_shared<Counter>();
    CHECK(e.attachOutput(NodeId{31}, counter) == engine::EngineError::None);

    // As in the earlier Faider, a device opens once: a second node on the same loopback (mono)
    // shares its stream, and both hear it. An output to the clock's own device is its buffer.
    CHECK(host.openStreams() == 1);
    CHECK(!e.apply({AddNode{node(3, NodeKind::Source, 1)}, AddNode{node(12, NodeKind::Channel, 1)}, AddNode{node(32, NodeKind::Output, 1)},
                    Connect{NodeId{3}, NodeId{12}}, Connect{NodeId{12}, NodeId{32}}}));
    auto loop2 = host.openInput("", true, 1, error);
    CHECK(loop2 != nullptr && loop2 != loop);
    CHECK(host.openStreams() == 1);
    if (loop2) CHECK(e.attachSource(NodeId{3}, loop2) == engine::EngineError::None);
    auto counter2 = std::make_shared<Counter>();
    CHECK(e.attachOutput(NodeId{32}, counter2) == engine::EngineError::None);
    auto own = host.openOutput("", 2, error);
    CHECK(own != nullptr && own == host.masterOutput());
    if (own) CHECK(windows::AudioHost::health(*own).direct);
    CHECK(host.openStreams() == 1);

    const double rate = pace(host, *counter, 2000);
    CHECK(counter2->frames.load() > 0 && counter2->finite.load());
    std::printf("on the device: %.0f frames/s\n", rate);
    CHECK(std::fabs(rate - e.sampleRate()) < e.sampleRate() * 0.05);
    CHECK(counter->finite.load());
    if (loop) {
        const auto h = windows::AudioHost::health(*loop);
        std::printf("loopback: %llu device frames, %u underruns, %u overruns\n", static_cast<unsigned long long>(h.deviceFrames),
                    h.underruns, h.overruns);
        CHECK(h.deviceFrames > 0 && h.overruns == 0 && !h.lost);
    }
    CHECK(host.maintain() == 0);  // nothing lost

    // The master goes away: the built-in clock carries on at the same pace; it comes back.
    host.fallBackToBuiltIn();
    CHECK(host.clock() == windows::AudioHost::Clock::BuiltIn);
    const double fallback = pace(host, *counter, 1000);
    std::printf("on the built-in clock: %.0f frames/s\n", fallback);
    CHECK(std::fabs(fallback - e.sampleRate()) < e.sampleRate() * 0.05);
    CHECK(host.maintain() == 1);
    CHECK(host.clock() == windows::AudioHost::Clock::Device);
    // (a stream just reopened takes a moment to deliver its first buffers: measured once it has)
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const double back = pace(host, *counter, 1000);
    std::printf("back on the device: %.0f frames/s\n", back);
    CHECK(std::fabs(back - e.sampleRate()) < e.sampleRate() * 0.05);

    // Another playback device stands in (silence on it), and the master takes the clock back.
    const std::string master = host.masterId();
    if (host.handOver()) {
        CHECK(host.handedOver() && host.masterId() != master);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const double standIn = pace(host, *counter, 1000);
        std::printf("on a stand-in: %.0f frames/s\n", standIn);
        CHECK(std::fabs(standIn - e.sampleRate()) < e.sampleRate() * 0.05);
        CHECK(host.maintain() == 1);
        CHECK(!host.handedOver() && host.clock() == windows::AudioHost::Clock::Device);
    } else {
        std::printf("stand-in: no other playback device at %.0f Hz: skipped\n", e.sampleRate());
        CHECK(host.clock() == windows::AudioHost::Clock::Device && !host.handedOver());
    }

    // An app: this test's own process (silent), as an app capture would hear Spotify.
    auto app = host.openApp(GetCurrentProcessId(), error);
    if (!app) std::printf("app capture: %s\n", error.c_str());
    CHECK(app != nullptr);
    CHECK(windows::processIsRunning(GetCurrentProcessId()));
    const auto apps = windows::listAudioApps();
    std::printf("%zu apps with audio sessions\n", apps.size());
    for (const auto& a : apps) {
        std::printf("  %s (%s)\n", a.name.c_str(), a.exe.c_str());
        CHECK(a.processId != 0 && !a.exe.empty() && !a.name.empty());
    }

    host.stop();
    CHECK(!host.running());
}

void asio() {
    // Which Windows endpoints are an ASIO driver's own hardware, and where they start among its channels.
    CHECK(windows::asioMatchesAdapter("Focusrite USB ASIO", "Focusrite USB Audio"));
    CHECK(!windows::asioMatchesAdapter("Focusrite Thunderbolt ASIO", "Focusrite USB Audio"));
    CHECK(!windows::asioMatchesAdapter("ASIO4ALL v2", "Realtek(R) Audio"));
    CHECK(!windows::asioMatchesAdapter("Focusrite USB ASIO", ""));
    CHECK(windows::asioFirstChannel("Analogue 3 + 4 (Focusrite USB Audio)") == 2);
    CHECK(windows::asioFirstChannel("Analogue 1 + 2 (Focusrite USB Audio)") == 0);
    CHECK(windows::asioFirstChannel("Speakers (Focusrite USB Audio)") == 0);
    CHECK(windows::asioFirstChannel("Speakers (2- USB Audio)") == 0);

    const auto drivers = windows::asioDrivers();
    std::printf("ASIO: %zu drivers, SDK %s\n", drivers.size(), windows::AsioDevice::available() ? "built in" : "not built in");
    for (const auto& d : drivers) CHECK(!d.name.empty() && d.clsid.size() == 38);
    char opt[8] = {};
    const bool optedIn = GetEnvironmentVariableA("FAIDER_TEST_ASIO", opt, sizeof opt) > 0 && std::string(opt) == "1";
    if (!optedIn || drivers.empty() || !windows::AsioDevice::available()) {
        std::printf("ASIO run skipped (set FAIDER_TEST_ASIO=1 to open %s for 2 s of silence)\n",
                    drivers.empty() ? "a driver" : drivers.front().name.c_str());
        return;
    }
    windows::AudioHost host;
    std::string error;
    const bool ok = host.startAsio(drivers.front().name, error);
    if (!ok) std::printf("ASIO %s: %s\n", drivers.front().name.c_str(), error.c_str());
    CHECK(ok);
    if (!ok) return;
    auto counter = countFrames(host);
    const double rate = pace(host, *counter, 2000);
    std::printf("ASIO %s: %.0f Hz, block %u, %.0f frames/s\n", drivers.front().name.c_str(), host.engine().sampleRate(),
                host.engine().maxFrames(), rate);
    CHECK(std::fabs(rate - host.engine().sampleRate()) < host.engine().sampleRate() * 0.05);
    CHECK(host.asioOutput(0, 2, error) != nullptr);
    CHECK(host.asioInput(1000, 2, error) == nullptr);
}

}  // namespace

// A source whose device isn't there yet (here an app not started; a headset switched on later is the
// same) opens on a later sync, and its failure is logged once, not on every try.
void bindLater() {
    if (windows::findAppProcess("PING.EXE")) {
        std::printf("bind later: ping.exe already running: skipped\n");
        return;
    }
    windows::AudioHost host;
    std::string error;
    CHECK(host.startBuiltIn(48000.0, 480, error));
    auto& e = host.engine();
    Node app = node(1, NodeKind::Source);
    app.deviceKey = "app:PING.EXE";
    CHECK(!e.apply({AddNode{app}, AddNode{node(2, NodeKind::Channel)}, Connect{NodeId{1}, NodeId{2}}}));
    windows::Binder binder(host);
    std::vector<std::string> lines;
    binder.log = [&](const std::string& s) {
        if (s.find(" took ") == std::string::npos) lines.push_back(s);  // (a slow attempt is said too)
    };

    CHECK(binder.sync() == 0);
    CHECK(binder.sync() == 0);
    CHECK(lines.size() == 1 && lines[0].find("couldn't open") != std::string::npos);
    CHECK(binder.streams().size() == 1 && !binder.streams()[0].open);

    // Start it (no window), then sync again.
    wchar_t command[] = L"ping.exe -n 30 127.0.0.1";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, command, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        std::printf("bind later: couldn't start ping.exe: skipped\n");
        return;
    }
    CHECK(binder.sync() == 0);  // failed twice: not tried again for a while...
    CHECK(binder.sync(true) == 1);  // ...unless asked (devices changed)
    CHECK(lines.size() == 2 && lines[1].find("opened") != std::string::npos);
    CHECK(binder.streams().size() == 1 && binder.streams()[0].open);
    CHECK(binder.sync() == 0);  // open: left alone
    TerminateProcess(pi.hProcess, 0);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

int main() {
    builtInClock();
    deviceClock();
    bindLater();
    asio();
    return finish("AudioHostTest");
}
