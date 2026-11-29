#pragma once

// One app's sound (and its child processes'), by Windows process loopback (Windows 10 2004+): no
// driver, the app keeps playing to its own device and Faider gets a copy of just that app.

#include <cstdint>
#include <string>
#include <vector>

namespace faider::windows {

struct AudioApp {
    uint32_t processId = 0;
    std::string exe;   // "Spotify.exe"
    std::string name;  // what it calls itself ("Spotify"), else the exe without ".exe"
};

// Apps with an audio session on any active playback device (not Faider itself).
std::vector<AudioApp> listAudioApps();

// The process to capture for an exe name: one playing audio if any (lowest id, so the choice is
// stable), else the top-level running copy (its children come with it), else 0.
uint32_t findAppProcess(const std::string& exe, bool* playing = nullptr);

bool processIsRunning(uint32_t processId);

}  // namespace faider::windows
