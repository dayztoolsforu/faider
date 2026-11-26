#include "Check.h"
#include "faider/devices/DeviceControl.h"

#include <cmath>
#include <map>
#include <optional>

using namespace faider::devices;

namespace {

// Stands in for Windows. `ignoreWrites` makes it report success without changing anything;
// `refuse` makes it report failure.
class FakeBackend : public DeviceBackend {
public:
    std::vector<DeviceInfo> devices;
    std::map<std::string, DeviceState> states;
    bool ignoreWrites = false;
    bool refuse = false;

    std::vector<DeviceInfo> list() const override { return devices; }
    std::optional<DeviceState> state(const std::string& id) const override {
        auto it = states.find(id);
        if (it == states.end()) return std::nullopt;
        return it->second;
    }
    bool setVolume(const std::string& id, float v) override {
        if (refuse) return false;
        if (!ignoreWrites) states[id].volume = v;
        return true;
    }
    bool setMuted(const std::string& id, bool m) override {
        if (refuse) return false;
        if (!ignoreWrites) states[id].muted = m;
        return true;
    }
    bool setDefault(const std::string& id, Role role) override {
        if (refuse) return false;
        if (ignoreWrites) return true;
        for (auto& [other, s] : states) s.defaultFor[static_cast<size_t>(role)] = other == id;
        return true;
    }
    std::map<std::string, DeviceFormat> formatNow;
    std::vector<DeviceFormat> offered{{48000, 24, 2, false}, {96000, 24, 2, false}, {48000, 32, 2, true}};
    std::optional<DeviceFormat> format(const std::string& id) const override {
        auto it = formatNow.find(id);
        if (it == formatNow.end()) return std::nullopt;
        return it->second;
    }
    std::vector<DeviceFormat> formats(const std::string&) const override { return offered; }
    bool setFormat(const std::string& id, const DeviceFormat& f) override {
        if (refuse) return false;
        if (!ignoreWrites) formatNow[id] = f;
        return true;
    }
    int enableWrites = 0;
    bool setEnabled(const std::string& id, bool enabled) override {
        if (refuse) return false;
        ++enableWrites;
        if (ignoreWrites) return true;
        for (auto& d : devices)
            if (d.id == id) d.enabled = enabled, d.present = enabled;
        return true;
    }
};

FakeBackend backend();

void formatsAndSwitching() {
    FakeBackend b = backend();
    b.formatNow["{speakers}"] = {48000, 24, 2, false};
    DeviceControl dc(b);
    // Only a format the device offers; read back.
    CHECK(dc.setFormat("{speakers}", {96000, 24, 2, false}) == DeviceError::None);
    CHECK(b.formatNow["{speakers}"].sampleRate == 96000);
    CHECK(dc.setFormat("{speakers}", {44100, 16, 2, false}) == DeviceError::Unsupported);
    CHECK(b.formatNow["{speakers}"].sampleRate == 96000);  // (nothing reached the device)
    CHECK(dc.setFormat("{headset}", {48000, 24, 2, false}) == DeviceError::NotPresent);
    b.ignoreWrites = true;
    CHECK(dc.setFormat("{speakers}", {48000, 32, 2, true}) == DeviceError::NotApplied);
    b.ignoreWrites = false;
    // Off and on again; what it already is changes nothing (no write at all).
    CHECK(dc.setEnabled("{speakers}", true) == DeviceError::None && b.enableWrites == 0);
    CHECK(dc.setEnabled("{speakers}", false) == DeviceError::None && !b.devices[0].enabled);
    CHECK(dc.setVolume("{speakers}", 0.5f) == DeviceError::NotPresent);  // (off: not present)
    CHECK(dc.setEnabled("{speakers}", true) == DeviceError::None && b.devices[0].enabled);
    CHECK(dc.setEnabled("{nowhere}", true) == DeviceError::NotFound);
    b.ignoreWrites = true;
    CHECK(dc.setEnabled("{speakers}", false) == DeviceError::NotApplied);
    b.ignoreWrites = false;
    b.refuse = true;
    CHECK(dc.setEnabled("{speakers}", false) == DeviceError::Refused);
}

FakeBackend backend() {
    FakeBackend b;
    b.devices = {
        {"{speakers}", "Speakers", Flow::Render, true},
        {"{headset}", "Headset", Flow::Render, false},
        {"{mic}", "Headset", Flow::Capture, true},
    };
    b.states["{speakers}"] = {};
    b.states["{headset}"] = {};
    b.states["{mic}"] = {};
    return b;
}

void setsAndConfirms() {
    FakeBackend b = backend();
    DeviceControl dc(b);
    CHECK(dc.setVolume("{speakers}", 0.25f) == DeviceError::None);
    CHECK(std::fabs(b.states["{speakers}"].volume - 0.25f) < 1e-6f);
    CHECK(dc.setMuted("{speakers}", true) == DeviceError::None);
    CHECK(b.states["{speakers}"].muted);
    CHECK(dc.setDefault("{speakers}", Role::Communications) == DeviceError::None);
    CHECK(b.states["{speakers}"].defaultFor[static_cast<size_t>(Role::Communications)]);
}

void refusesBadRequests() {
    FakeBackend b = backend();
    DeviceControl dc(b);
    CHECK(dc.setVolume("{speakers}", std::nanf("")) == DeviceError::InvalidValue);
    CHECK(dc.setVolume("{speakers}", 1.5f) == DeviceError::InvalidValue);
    CHECK(dc.setVolume("{speakers}", -0.1f) == DeviceError::InvalidValue);
    CHECK(dc.setVolume("{nowhere}", 0.5f) == DeviceError::NotFound);
    CHECK(dc.setVolume("{headset}", 0.5f) == DeviceError::NotPresent);
    CHECK(dc.setMuted("{headset}", true) == DeviceError::NotPresent);
    CHECK(dc.setDefault("{nowhere}", Role::Console) == DeviceError::NotFound);
    CHECK(dc.setDefault("{speakers}", static_cast<Role>(7)) == DeviceError::InvalidValue);
    CHECK(b.states["{speakers}"].volume == 1.0f);  // nothing reached the device
}

void reportsWhatTheDeviceDid() {
    FakeBackend b = backend();
    DeviceControl dc(b);
    b.refuse = true;
    CHECK(dc.setVolume("{speakers}", 0.5f) == DeviceError::Refused);
    b.refuse = false;
    b.ignoreWrites = true;
    CHECK(dc.setVolume("{speakers}", 0.5f) == DeviceError::NotApplied);
    CHECK(dc.setMuted("{speakers}", true) == DeviceError::NotApplied);
    CHECK(dc.setDefault("{speakers}", Role::Console) == DeviceError::NotApplied);
}

void resolvesByIdThenName() {
    FakeBackend b = backend();
    DeviceControl dc(b);
    auto byId = dc.resolve({"{speakers}", "Old name", Flow::Render});
    CHECK(byId && byId->id == "{speakers}");

    // Reinstalled: new id, same name.
    b.devices[0].id = "{speakers-2}";
    auto byName = dc.resolve({"{speakers}", "Speakers", Flow::Render});
    CHECK(byName && byName->id == "{speakers-2}");

    // The name is matched within the flow only, and only to a present device.
    auto mic = dc.resolve({"", "Headset", Flow::Capture});
    CHECK(mic && mic->id == "{mic}");
    CHECK(!dc.resolve({"", "Headset", Flow::Render}));

    // Two present devices with one name: no guess.
    b.devices.push_back({"{speakers-3}", "Speakers", Flow::Render, true});
    CHECK(!dc.resolve({"{gone}", "Speakers", Flow::Render}));
}

}  // namespace

int main() {
    setsAndConfirms();
    refusesBadRequests();
    reportsWhatTheDeviceDid();
    resolvesByIdThenName();
    formatsAndSwitching();
    return finish("DeviceControlTest");
}
