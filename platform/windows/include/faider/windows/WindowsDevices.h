#pragma once

// The Windows device backend for DeviceControl: Core Audio (IMMDeviceEnumerator) for the list and
// each device's volume and mute (IAudioEndpointVolume), and the Sound settings' own interface
// (IPolicyConfig) for the default devices. Ids are Windows' endpoint ids, as UTF-8.
//
// Any thread: each call sets up COM for itself if the thread hasn't.

#include "faider/devices/DeviceControl.h"

#include <memory>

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
    // The device's format (Sound settings' "Default Format") and the ones it takes, through the
    // same interface as the defaults; switching a device on and off as Sound settings does.
    std::optional<devices::DeviceFormat> format(const std::string& id) const override;
    std::vector<devices::DeviceFormat> formats(const std::string& id) const override;
    bool setFormat(const std::string& id, const devices::DeviceFormat& format) override;
    bool setEnabled(const std::string& id, bool enabled) override;
};

// Windows' notifications of audio devices coming, going, changing state or default. They arrive
// on a system thread and only raise a flag; take() reads and lowers it (any thread).
class DeviceWatcher {
public:
    DeviceWatcher();
    ~DeviceWatcher();
    DeviceWatcher(const DeviceWatcher&) = delete;
    DeviceWatcher& operator=(const DeviceWatcher&) = delete;
    bool watching() const;
    bool take();
    uint64_t notifications() const;  // how many there have been

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace faider::windows
