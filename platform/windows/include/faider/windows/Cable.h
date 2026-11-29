#pragma once

// VB-CABLE's own settings (VB-Audio's virtual cable: what apps hear as the mic Faider feeds): its
// sample rate and its most latency, in the registry where its driver reads them
// (HKLM\SOFTWARE\VB-Audio\Cable), taking effect when the cable restarts.

#include <string>

namespace faider::windows {

struct CableSettings {
    bool installed = false;
    int sampleRate = 0;  // Hz
    int latency = 0;     // samples, the most it buffers
};

CableSettings readCable();

// Writes both values and restarts the cable (pnputil), in one command Windows asks an
// administrator to approve. False if it couldn't be started or wasn't approved: nothing changed.
// `restarted` says whether the cable's device was found to restart (if not, Windows must restart).
bool applyCable(int sampleRate, int latency, bool& restarted, std::string& error);

// The device instance id of the first sound device whose description or name holds `text`.
std::string findSoundDevice(const std::string& text);

}  // namespace faider::windows
