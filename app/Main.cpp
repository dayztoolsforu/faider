// faider: runs the engine on this machine's audio devices and answers the control protocol on
// ws://127.0.0.1:7290 (and OSC on udp 127.0.0.1:7291). There is no window yet; the console UI
// (milestone 7) and the Stream Deck plugin talk to it, as can anything that speaks the protocol.
//
//   faider [--clock] [--master <device id>] [--port <ws port>] [--osc <osc port>] [--session <file>]
//
// The session (graph and stacks) is loaded at start and saved on exit, by default in
// %APPDATA%\Faider-next\session.json. A node's "device" says what it's bound to:
//   output: "master" (the device the engine runs on), or a playback device's id
//   source: "default" (the default microphone), "loopback:<playback id>" (what it plays),
//           "app:<exe name>" (one app's sound), or a recording device's id

#include "faider/control/Controller.h"
#include "faider/control/Osc.h"
#include "faider/control/WebSocket.h"
#include "faider/hosts/Catalog.h"
#include "faider/windows/AppCapture.h"
#include "faider/windows/AudioHost.h"
#include "faider/windows/WindowsDevices.h"

#define NOMINMAX
#include <windows.h>
#include <shlobj.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <thread>

using namespace faider;

namespace {

std::atomic<bool> g_quit{false};
BOOL WINAPI onConsole(DWORD) {
    g_quit = true;
    return TRUE;
}

std::filesystem::path defaultSession() {
    PWSTR base = nullptr;
    std::filesystem::path p = ".";
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &base))) {
        p = std::filesystem::path(base) / "Faider-next";
        CoTaskMemFree(base);
    }
    return p / "session.json";
}

// Opens what each node's "device" names, once per node, and attaches it.
class Binder {
public:
    explicit Binder(windows::AudioHost& host) : host_(host) {}

    void sync() {
        auto& e = host_.engine();
        for (const auto& n : e.graph().nodes()) {
            if (n.deviceKey.empty() || bound_.count(n.id.value) && bound_[n.id.value] == n.deviceKey) continue;
            std::string error;
            bool ok = false;
            if (n.kind == graph::NodeKind::Output) {
                auto port = n.deviceKey == "master" ? host_.masterOutput() : host_.openOutput(n.deviceKey, n.channels, error);
                ok = port && e.attachOutput(n.id, port) == engine::EngineError::None;
            } else if (n.kind == graph::NodeKind::Source) {
                std::shared_ptr<engine::SourcePort> port;
                if (n.deviceKey == "default") port = host_.openInput("", false, n.channels, error);
                else if (n.deviceKey.rfind("loopback:", 0) == 0) port = host_.openInput(n.deviceKey.substr(9), true, n.channels, error);
                else if (n.deviceKey.rfind("app:", 0) == 0) {
                    const uint32_t pid = windows::findAppProcess(n.deviceKey.substr(4));
                    if (pid) port = host_.openApp(pid, error);
                    else error = n.deviceKey.substr(4) + " isn't running";
                } else port = host_.openInput(n.deviceKey, false, n.channels, error);
                ok = port && e.attachSource(n.id, port) == engine::EngineError::None;
            }
            bound_[n.id.value] = n.deviceKey;
            std::printf(ok ? "%s: %s\n" : "%s: couldn't open %s (%s)\n", n.name.c_str(), n.deviceKey.c_str(), error.c_str());
        }
        std::erase_if(bound_, [&](const auto& b) { return !e.graph().find(graph::NodeId{b.first}); });
    }

private:
    windows::AudioHost& host_;
    std::map<uint32_t, std::string> bound_;
};

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // (a log that shows at once, even if it's killed)
    bool clock = false;
    std::string master;
    uint16_t wsPort = 7290, oscPort = 7291;
    std::filesystem::path sessionFile = defaultSession();
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--clock") clock = true;
        else if (a == "--master") master = next();
        else if (a == "--port") wsPort = static_cast<uint16_t>(std::stoi(next()));
        else if (a == "--osc") oscPort = static_cast<uint16_t>(std::stoi(next()));
        else if (a == "--session") sessionFile = next();
        else {
            std::printf("usage: faider [--clock] [--master <device id>] [--port <ws>] [--osc <osc>] [--session <file>]\n");
            return 2;
        }
    }
    SetConsoleCtrlHandler(onConsole, TRUE);

    windows::AudioHost host;
    std::string error;
    if (clock ? !host.startBuiltIn(48000.0, 480, error) : !host.start(master, error)) {
        std::printf("audio: %s\n", error.c_str());
        return 1;
    }
    std::printf("audio: %.0f Hz, %u-frame blocks, %s\n", host.engine().sampleRate(), host.engine().maxFrames(),
                clock ? "the built-in clock" : "on the playback device");

    windows::WindowsDevices backend;
    devices::DeviceControl devices(backend);
    hosts::Catalog catalog;
    control::Controller controller(host.engine(), &devices, &catalog);
    Binder binder(host);
    controller.onGraphChanged = [&] { binder.sync(); };

    if (std::ifstream in{sessionFile}) {
        std::stringstream text;
        text << in.rdbuf();
        auto json = control::Json::parse(text.str(), nullptr, false);
        const std::string why = json.is_discarded() ? "not JSON" : controller.loadSession(json);
        std::printf(why.empty() ? "session: %s\n" : "session: %s wasn't loaded (%s)\n", sessionFile.string().c_str(), why.c_str());
    }

    control::WebSocketServer ws;
    control::OscServer osc;
    if (!ws.start(wsPort, error)) std::printf("control: %s\n", error.c_str());
    else std::printf("control: ws://127.0.0.1:%u\n", ws.port());
    if (!osc.start(oscPort, error)) std::printf("osc: %s\n", error.c_str());
    else std::printf("osc: udp 127.0.0.1:%u\n", osc.port());
    std::printf("Ctrl+C to quit.\n");

    while (!g_quit.load()) {
        controller.serve(&ws, &osc);
        if (host.maintain()) std::printf("devices: reopened or switched what came back\n");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    std::filesystem::create_directories(sessionFile.parent_path());
    std::ofstream(sessionFile) << controller.session().dump(2);
    std::printf("session saved: %s\n", sessionFile.string().c_str());
    ws.stop();
    osc.stop();
    host.stop();
    return 0;
}
