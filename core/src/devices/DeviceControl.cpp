#include "faider/devices/DeviceControl.h"

#include <algorithm>
#include <cmath>

namespace faider::devices {

namespace {
constexpr float kVolumeTolerance = 0.001f;
}

const char* toString(DeviceError error) {
    switch (error) {
        case DeviceError::None: return "done";
        case DeviceError::NotFound: return "no such device";
        case DeviceError::NotPresent: return "the device isn't connected";
        case DeviceError::InvalidValue: return "value out of range";
        case DeviceError::Refused: return "the system refused";
        case DeviceError::NotApplied: return "the device didn't take the change";
        case DeviceError::Unsupported: return "the device doesn't take that format";
    }
    return "?";
}

DeviceError DeviceControl::setFormat(const std::string& id, const DeviceFormat& format) {
    if (DeviceError e = checkPresent(id); e != DeviceError::None) return e;
    const auto offered = backend_.formats(id);
    if (std::find(offered.begin(), offered.end(), format) == offered.end()) return DeviceError::Unsupported;
    if (!backend_.setFormat(id, format)) return DeviceError::Refused;
    auto now = backend_.format(id);
    if (!now || !(*now == format)) return DeviceError::NotApplied;
    return DeviceError::None;
}

DeviceError DeviceControl::setEnabled(const std::string& id, bool enabled) {
    auto find = [&]() -> std::optional<DeviceInfo> {
        for (const DeviceInfo& d : backend_.list())
            if (d.id == id) return d;
        return std::nullopt;
    };
    const auto before = find();
    if (!before) return DeviceError::NotFound;
    if (before->enabled == enabled) return DeviceError::None;
    if (!backend_.setEnabled(id, enabled)) return DeviceError::Refused;
    const auto after = find();
    if (!after || after->enabled != enabled) return DeviceError::NotApplied;
    return DeviceError::None;
}

std::optional<DeviceInfo> DeviceControl::resolve(const DeviceKey& key) const {
    const std::vector<DeviceInfo> devices = backend_.list();
    for (const DeviceInfo& d : devices)
        if (!key.id.empty() && d.id == key.id && d.present) return d;

    std::optional<DeviceInfo> byName;
    for (const DeviceInfo& d : devices) {
        if (!d.present || d.flow != key.flow || key.name.empty() || d.name != key.name) continue;
        if (byName) return std::nullopt;  // two devices share the name: don't guess
        byName = d;
    }
    return byName;
}

DeviceError DeviceControl::checkPresent(const std::string& id) const {
    for (const DeviceInfo& d : backend_.list())
        if (d.id == id) return d.present ? DeviceError::None : DeviceError::NotPresent;
    return DeviceError::NotFound;
}

DeviceError DeviceControl::setVolume(const std::string& id, float volume) {
    if (!std::isfinite(volume) || volume < 0.0f || volume > 1.0f) return DeviceError::InvalidValue;
    if (DeviceError e = checkPresent(id); e != DeviceError::None) return e;
    if (!backend_.setVolume(id, volume)) return DeviceError::Refused;
    auto now = backend_.state(id);
    if (!now || std::fabs(now->volume - volume) > kVolumeTolerance) return DeviceError::NotApplied;
    return DeviceError::None;
}

DeviceError DeviceControl::setMuted(const std::string& id, bool muted) {
    if (DeviceError e = checkPresent(id); e != DeviceError::None) return e;
    if (!backend_.setMuted(id, muted)) return DeviceError::Refused;
    auto now = backend_.state(id);
    if (!now || now->muted != muted) return DeviceError::NotApplied;
    return DeviceError::None;
}

DeviceError DeviceControl::setDefault(const std::string& id, Role role) {
    const auto r = static_cast<size_t>(role);
    if (r >= kRoleCount) return DeviceError::InvalidValue;
    if (DeviceError e = checkPresent(id); e != DeviceError::None) return e;
    if (!backend_.setDefault(id, role)) return DeviceError::Refused;
    auto now = backend_.state(id);
    if (!now || !now->defaultFor[r]) return DeviceError::NotApplied;
    return DeviceError::None;
}

}  // namespace faider::devices
