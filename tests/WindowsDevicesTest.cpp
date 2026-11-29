// The Windows device backend against this machine's real devices. It changes nothing: every write
// sets a device to what it already is (its own volume, its own mute, the default that already is),
// which still goes through Windows and is read back. A machine with no audio devices (a build
// machine) passes with nothing to check.

#include "Check.h"
#include "faider/devices/DeviceControl.h"
#include "faider/windows/Cable.h"
#include "faider/windows/MidiInputs.h"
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
            std::printf("  %s: %u Hz %u-bit%s x%u, %zu formats offered\n", d.name.c_str(), format->sampleRate, format->bits,
                        format->floating ? " float" : "", format->channels, offered.size());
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
    return finish("WindowsDevicesTest");
}
