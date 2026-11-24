#pragma once

// Opens what each node's "device" names and attaches it to the engine, once per node (again if the
// device changes). Shared by the faider program and the console.
//   output: "master" (the device the engine runs on), or a playback device's id
//   source: "default" (the default microphone), "loopback:<playback id>" (what it plays),
//           "app:<exe name>" (one app's sound), or a recording device's id

#include "faider/windows/AudioHost.h"

#include <functional>
#include <map>
#include <string>

namespace faider::windows {

class Binder {
public:
    explicit Binder(AudioHost& host) : host_(host) {}
    // Binds what's new; reports each result through `log` (if set).
    void sync();
    std::function<void(const std::string&)> log;

private:
    AudioHost& host_;
    std::map<uint32_t, std::string> bound_;
};

}  // namespace faider::windows
