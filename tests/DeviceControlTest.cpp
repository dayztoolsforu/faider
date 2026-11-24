#include "Check.h"
#include "faider/devices/DeviceControl.h"

#include <cmath>
#include <map>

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
};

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
    return finish("DeviceControlTest");
}
