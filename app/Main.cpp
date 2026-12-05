// faider: runs the engine on this machine's audio devices and answers the control protocol on
// ws://127.0.0.1:7290 (and OSC on udp 127.0.0.1:7291). There is no window yet; the console UI
// (milestone 7) and the Stream Deck plugin talk to it, as can anything that speaks the protocol.
//
//   faider [--clock] [--master <device id>] [--port <ws port>] [--osc <osc port>] [--osc-network] [--session <file>]
//   (--osc-network: OSC from other devices too, not only this PC)
//
// The session (graph and stacks) is loaded at start and saved on exit, by default in
// %APPDATA%\Faider-next\session.json. A node's "device" says what it's bound to:
//   output: "master" (the device the engine runs on), or a playback device's id
//   source: "default" (the default microphone), "loopback:<playback id>" (what it plays),
//           "app:<exe name>" (one app's sound), or a recording device's id

#include "faider/control/Controller.h"
#include "faider/control/Osc.h"
#include "faider/Version.h"
#include "faider/control/Plugins.h"
#include "faider/control/WebSocket.h"
#include "faider/hosts/Catalog.h"
#include "faider/hosts/Extensions.h"
#include "faider/windows/AppCapture.h"
#include "faider/windows/Binder.h"
#include "faider/windows/MediaFile.h"
#include "faider/windows/MidiInputs.h"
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

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // (a log that shows at once, even if it's killed)
    bool clock = false;
    std::string master;
    uint16_t wsPort = 7290, oscPort = 7291;
    bool oscNetwork = false;
    std::filesystem::path sessionFile = defaultSession();
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--clock") clock = true;
        else if (a == "--master") master = next();
        else if (a == "--port") wsPort = static_cast<uint16_t>(std::stoi(next()));
        else if (a == "--osc") oscPort = static_cast<uint16_t>(std::stoi(next()));
        else if (a == "--osc-network") oscNetwork = true;
        else if (a == "--session") sessionFile = next();
        else if (a == "--version") {
            std::printf("faider %s (control protocol %d)\n", FAIDER_VERSION, FAIDER_PROTOCOL_VERSION);
            return 0;
        } else {
            std::printf("usage: faider [--clock] [--master <device id>] [--port <ws>] [--osc <osc>] [--osc-network] [--session <file>] [--version]\n");
            return 2;
        }
    }
    SetConsoleCtrlHandler(onConsole, TRUE);
    std::printf("faider %s\n", FAIDER_VERSION);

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
    hosts::Extensions extensions;
    {
        char exe[MAX_PATH];
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        const std::string tool = std::filesystem::path(exe).replace_filename("faider-scan.exe").string();
        extensions.loadFolder(hosts::Extensions::folder(), tool, [](const std::string& s) { std::printf("extension %s\n", s.c_str()); });
    }
    control::Controller controller(host.engine(), &devices, &catalog, &extensions);
    controller.setAudioOpener(windows::openAudioFile);
    controller.setAppLister([] {
        control::Json list = control::Json::array();
        for (const auto& a : windows::listAudioApps()) list.push_back({{"exe", a.exe}, {"name", a.name}, {"pid", a.processId}});
        return list;
    });
    windows::Binder binder(host);
    binder.log = [](const std::string& s) { std::printf("%s\n", s.c_str()); };
    controller.onGraphChanged = [&] { binder.sync(); };

    // The plugins found before (the console's list; any whose file has gone left out).
    const std::string pluginsFile = (sessionFile.parent_path() / "plugins.json").string();
    if (const size_t gone = control::loadPlugins(catalog, pluginsFile)) std::printf("plugins: %zu gone, taken off the list\n", gone);
    std::printf("plugins: %zu known\n", catalog.size());

    if (std::ifstream in{sessionFile}) {
        std::stringstream text;
        text << in.rdbuf();
        auto json = control::Json::parse(text.str(), nullptr, false);
        const std::string why = json.is_discarded() ? "not JSON" : controller.loadSession(json);
        std::printf(why.empty() ? "session: %s\n" : "session: %s wasn't loaded (%s)\n", sessionFile.string().c_str(), why.c_str());
        for (const auto& w : controller.loadWarnings()) std::printf("session: not found, so left out: %s\n", w.c_str());
    }

    windows::MidiInputs midi;
    const auto midiNames = midi.openAll();
    controller.setMidiDevices(midiNames);
    std::printf("midi: %zu inputs\n", midiNames.size());

    control::WebSocketServer ws;
    control::OscServer osc;
    if (!ws.start(wsPort, error)) std::printf("control: %s\n", error.c_str());
    else std::printf("control: ws://127.0.0.1:%u\n", ws.port());
    if (!osc.start(oscPort, error, oscNetwork)) std::printf("osc: %s\n", error.c_str());
    else std::printf("osc: udp %s:%u\n", oscNetwork ? "any address" : "127.0.0.1", osc.port());
    windows::DeviceWatcher watcher;
    std::printf(watcher.watching() ? "devices: watching for changes\n" : "devices: no change notifications (checked every 2 s)\n");
    std::printf("Ctrl+C to quit.\n");

    uint64_t ticks = 0;
    while (!g_quit.load()) {
        for (const auto& m : midi.take()) controller.midi({m.device, m.status, m.data1, m.data2});
        controller.serve(&ws, &osc);
        // Devices: at once when Windows says something changed; every 2 s anyway.
        const bool changed = watcher.take();
        if (changed || ++ticks % 400 == 0) {
            const auto clockBefore = std::make_pair(host.clock(), host.masterId());
            if (host.maintain()) std::printf("devices: reopened or switched what came back\n");
            if (std::make_pair(host.clock(), host.masterId()) != clockBefore)
                std::printf("clock: %s\n", host.clock() == windows::AudioHost::Clock::BuiltIn ? "the built-in clock"
                                           : host.handedOver() ? ("stand-in " + host.masterId()).c_str() : ("the master " + host.masterId()).c_str());
            binder.sync();  // anything that couldn't be opened before (it logs what opens)
            if (changed) controller.devicesChanged();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    std::filesystem::create_directories(sessionFile.parent_path());
    std::ofstream(sessionFile) << controller.session().dump(2);
    std::printf("session saved: %s\n", sessionFile.string().c_str());
    std::string why;
    if (!control::savePlugins(catalog, pluginsFile, why)) std::printf("plugins: %s\n", why.c_str());
    ws.stop();
    osc.stop();
    host.stop();
    return 0;
}
