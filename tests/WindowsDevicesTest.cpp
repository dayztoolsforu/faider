// The Windows device backend against this machine's real devices. It changes nothing: every write
// sets a device to what it already is (its own volume, its own mute, the default that already is),
// which still goes through Windows and is read back. A machine with no audio devices (a build
// machine) passes with nothing to check.

#include "Check.h"
#include "faider/devices/DeviceControl.h"
#include "faider/windows/MidiInputs.h"
#include "faider/windows/WindowsDevices.h"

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

    CHECK(!backend.state("{no such device}").has_value());
    CHECK(control.setVolume("{no such device}", 0.5f) == DeviceError::NotFound);
    return finish("WindowsDevicesTest");
}
