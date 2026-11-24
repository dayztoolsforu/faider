#pragma once

// The Windows device backend for DeviceControl: Core Audio (IMMDeviceEnumerator) for the list and
// each device's volume and mute (IAudioEndpointVolume), and the Sound settings' own interface
// (IPolicyConfig) for the default devices. Ids are Windows' endpoint ids, as UTF-8.
//
// Any thread: each call sets up COM for itself if the thread hasn't.

#include "faider/devices/DeviceControl.h"

namespace faider::windows {

class WindowsDevices : public devices::DeviceBackend {
public:
    // Active, disabled and unplugged endpoints (present: active only). Not-present ones (drivers
    // removed) are left out.
    std::vector<devices::DeviceInfo> list() const override;
    std::optional<devices::DeviceState> state(const std::string& id) const override;
    bool setVolume(const std::string& id, float volume) override;
    bool setMuted(const std::string& id, bool muted) override;
    bool setDefault(const std::string& id, devices::Role role) override;
};

}  // namespace faider::windows
