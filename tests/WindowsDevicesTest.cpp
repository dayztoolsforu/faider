// The Windows device backend against this machine's real devices. It changes nothing: every write
// sets a device to what it already is (its own volume, its own mute, the default that already is),
// which still goes through Windows and is read back. A machine with no audio devices (a build
// machine) passes with nothing to check.

#include "Check.h"
#include "faider/devices/DeviceControl.h"
#include "faider/windows/AudioBoost.h"
#include "faider/windows/Cable.h"
#include "faider/windows/MidiInputs.h"
#include "faider/windows/Unelevated.h"
#include "faider/windows/WindowsDevices.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

using namespace faider::devices;

int main() {
    faider::windows::WindowsDevices backend;
    DeviceControl control(backend);

    const auto devices = backend.list();
    std::printf("%zu devices (%zu present)\n", devices.size(),
                static_cast<size_t>(std::count_if(devices.begin(), devices.end(), [](const DeviceInfo& d) { return d.present; })));
    std::set<std::string> ids;
    std::array<int, kRoleCount> renderDefaults{}, captureDefaults{};
    for (const DeviceInfo& d : devices) {
        CHECK(!d.id.empty());
        CHECK(ids.insert(d.id).second);
        if (!d.present) {
            CHECK(!backend.state(d.id).has_value());
            CHECK(control.setVolume(d.id, 0.5f) == DeviceError::NotPresent);
            continue;
        }
        CHECK(!d.adapter.empty());  // (the hardware it's part of: how an ASIO driver's own endpoints are found)
        auto s = backend.state(d.id);
        CHECK(s.has_value());
        if (!s) continue;
        CHECK(s->volume >= 0.0f && s->volume <= 1.0f);
        for (size_t r = 0; r < kRoleCount; ++r)
            if (s->defaultFor[r]) ++(d.flow == Flow::Render ? renderDefaults : captureDefaults)[r];

        // Writes that change nothing, confirmed by reading back.
        CHECK(control.setVolume(d.id, s->volume) == DeviceError::None);
        CHECK(control.setMuted(d.id, s->muted) == DeviceError::None);
        for (size_t r = 0; r < kRoleCount; ++r)
            if (s->defaultFor[r]) CHECK(control.setDefault(d.id, static_cast<Role>(r)) == DeviceError::None);

        auto byId = control.resolve({d.id, "", d.flow});
        CHECK(byId && byId->id == d.id);
        auto after = backend.state(d.id);
        CHECK(after && std::fabs(after->volume - s->volume) < 0.001f && after->muted == s->muted);

        // Its format, read; the formats it takes (asking opens nothing) include it.
        const auto format = backend.format(d.id);
        CHECK(format.has_value());
        if (format) {
            const auto offered = backend.formats(d.id);
            std::printf("  %s [%s]: %u Hz %u-bit%s x%u, %zu formats offered\n", d.name.c_str(), d.adapter.c_str(), format->sampleRate,
                        format->bits, format->floating ? " float" : "", format->channels, offered.size());
            CHECK(format->sampleRate >= 8000 && format->channels >= 1);
            CHECK(std::find(offered.begin(), offered.end(), *format) != offered.end());
            // Setting the format it already has makes Windows restart the device's audio (a
            // moment's gap): only when asked for (FAIDER_TEST_DEVICE_FORMAT=1).
            char flag[4] = {};
            if (GetEnvironmentVariableA("FAIDER_TEST_DEVICE_FORMAT", flag, sizeof(flag)) && flag[0] == '1')
                CHECK(control.setFormat(d.id, *format) == DeviceError::None);
        }
        // On already: switching it on changes nothing (no call reaches Windows).
        CHECK(d.enabled && control.setEnabled(d.id, true) == DeviceError::None);
    }
    // Windows' change notifications: registered.
    {
        faider::windows::DeviceWatcher watcher;
        CHECK(watcher.watching());
        std::printf("device notifications: %s\n", watcher.watching() ? "registered" : "not available");
    }
    // At most one default per flow and role.
    for (size_t r = 0; r < kRoleCount; ++r) CHECK(renderDefaults[r] <= 1 && captureDefaults[r] <= 1);

    // MIDI inputs: listed, opened (listening only) and closed again.
    const auto midiNames = faider::windows::MidiInputs::devices();
    {
        faider::windows::MidiInputs midi;
        const auto opened = midi.openAll();
        std::printf("%zu MIDI inputs, %zu opened\n", midiNames.size(), opened.size());
        CHECK(opened.size() <= midiNames.size());
        midi.take();
    }

    // VB-CABLE's settings: read only (applying them asks an administrator, so it isn't run here).
    {
        const auto cable = faider::windows::readCable();
        std::printf("VB-CABLE: %s", cable.installed ? "installed" : "not installed");
        if (cable.installed) std::printf(", %d Hz, %d samples max, device %s", cable.sampleRate, cable.latency,
                                         faider::windows::findSoundDevice("VB-Audio Virtual Cable").c_str());
        std::printf("\n");
        CHECK(!cable.installed || (cable.sampleRate >= 8000 && cable.latency > 0));
    }

    CHECK(!backend.state("{no such device}").has_value());
    CHECK(control.setVolume("{no such device}", 0.5f) == DeviceError::NotFound);

    // Windows audio boost: the helper's command line, where it may be started from, which audiodg is
    // Windows' own, and the watch. Reading audiodg changes nothing; the helper isn't started here.
    {
        namespace b = faider::windows::boost;
        CHECK(b::parseArgs({"--boost-audiodg"}, 8).valid && !b::parseArgs({"--boost-audiodg"}, 8).back);
        CHECK(b::parseArgs({"--unboost-audiodg"}, 8).back);
        CHECK(b::parseArgs({"--boost-audiodg", "--pin-core", "7"}, 8).pinCore == 7);
        CHECK(!b::parseArgs({"--boost-audiodg", "--pin-core", "8"}, 8).valid);
        CHECK(!b::parseArgs({"--boost-audiodg", "--unboost-audiodg"}, 8).valid);
        CHECK(!b::parseArgs({"--unboost-audiodg", "--pin-core", "1"}, 8).valid);
        CHECK(!b::parseArgs({"--boost-audiodg", "--pin-core", "-1"}, 8).valid);
        CHECK(!b::parseArgs({"--boost-audiodg", "x"}, 8).valid);
        CHECK(!b::parseArgs({}, 8).valid);
        const std::vector<std::string> pf{"C:\\Program Files", "C:\\Program Files (x86)"};
        CHECK(b::canElevateFrom("C:\\Program Files\\Faider-next", pf));
        CHECK(b::canElevateFrom("c:/program files/Faider-next/", pf));
        CHECK(!b::canElevateFrom("C:\\Program Files Evil\\Faider", pf));
        CHECK(!b::canElevateFrom("C:\\Program Files\\..\\Users\\x", pf));
        CHECK(!b::canElevateFrom("C:\\Users\\x\\AppData\\Local\\Programs\\Faider-next", pf));
        CHECK(b::isWindowsAudiodg("C:\\Windows\\System32\\AUDIODG.EXE", "C:\\Windows\\System32\\"));
        CHECK(!b::isWindowsAudiodg("C:\\Temp\\audiodg.exe", "C:\\Windows\\System32"));
        b::Watch w;
        CHECK(w.update(true, {10, b::Priority::high, -1}) == b::Watch::News::none);
        CHECK(w.update(true, {10, b::Priority::normal, -1}) == b::Watch::News::droppedBack);
        CHECK(w.update(true, {10, b::Priority::normal, -1}) == b::Watch::News::none);  // (said once)
        CHECK(w.update(true, {11, b::Priority::normal, -1}) == b::Watch::News::restarted);
        CHECK(w.update(false, {11, b::Priority::normal, -1}) == b::Watch::News::none);
        CHECK(b::describe(b::ok, false) != b::describe(b::ok, true));
        const auto now = b::read();
        std::printf("audiodg: pid %u, %s priority\n", now.pid, b::priorityName(now.priority));
        CHECK(b::coreCount() >= 1);
        std::printf("boost may ask Windows from here: %s\n", b::canElevate() ? "yes" : "no");

        // User rights: what this run has, and the desktop's shell (the console restarts with the shell's).
        std::printf("elevated: %s, shell elevated: %s\n", faider::windows::unelevated::isElevated() ? "yes" : "no",
                    faider::windows::unelevated::shellIsElevated() ? "yes" : "no");

        // Start with Windows: a value of this test's own, set and removed.
        const std::wstring name = L"Faider WindowsDevicesTest";
        CHECK(faider::windows::startup::set(name, L"\"C:\\x.exe\" --tray", true) && faider::windows::startup::enabled(name));
        CHECK(faider::windows::startup::set(name, L"", false) && !faider::windows::startup::enabled(name));
        CHECK(faider::windows::startup::set(name, L"", false));  // (already gone: fine)
    }
    return finish("WindowsDevicesTest");
}
