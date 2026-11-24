#pragma once

// Control of the devices Faider sends audio to and takes it from: volume, mute and Windows'
// default roles. DeviceBackend talks to the system (Windows Core Audio in the engine milestone, a
// fake in tests). DeviceControl is what the rest of Faider uses: it checks every request first,
// makes it, then reads the device back and reports NotApplied if the device didn't take it.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace faider::devices {

enum class Flow : uint8_t { Render, Capture };
enum class Role : uint8_t { Console, Multimedia, Communications };
inline constexpr size_t kRoleCount = 3;

struct DeviceInfo {
    std::string id;    // the system's endpoint id; can change when a device is reinstalled
    std::string name;  // the friendly name, used when the id is no longer found
    Flow flow = Flow::Render;
    bool present = true;
};

struct DeviceState {
    float volume = 1.0f;  // 0..1, the device's own (Windows) volume
    bool muted = false;
    std::array<bool, kRoleCount> defaultFor{};
};

// How Faider remembers a device: by id, falling back to the name.
struct DeviceKey {
    std::string id;
    std::string name;
    Flow flow = Flow::Render;
};

enum class DeviceError : uint8_t {
    None,
    NotFound,      // no device with that id
    NotPresent,    // known but unplugged or disabled
    InvalidValue,  // the request itself is out of range
    Refused,       // the system said no
    NotApplied,    // the system said yes but reading back shows otherwise
};

const char* toString(DeviceError error);

class DeviceBackend {
public:
    virtual ~DeviceBackend() = default;
    virtual std::vector<DeviceInfo> list() const = 0;
    virtual std::optional<DeviceState> state(const std::string& id) const = 0;
    virtual bool setVolume(const std::string& id, float volume) = 0;
    virtual bool setMuted(const std::string& id, bool muted) = 0;
    virtual bool setDefault(const std::string& id, Role role) = 0;
};

class DeviceControl {
public:
    explicit DeviceControl(DeviceBackend& backend) : backend_(backend) {}
    DeviceBackend& backend() const { return backend_; }

    // The device a key means now: the present device with its id, otherwise the one present
    // device of that flow with its name. None if absent or the name is ambiguous.
    std::optional<DeviceInfo> resolve(const DeviceKey& key) const;

    DeviceError setVolume(const std::string& id, float volume);
    DeviceError setMuted(const std::string& id, bool muted);
    DeviceError setDefault(const std::string& id, Role role);

private:
    DeviceError checkPresent(const std::string& id) const;

    DeviceBackend& backend_;
};

}  // namespace faider::devices
