#pragma once

// Audio files through Windows' Media Foundation: whatever it decodes (WAV, MP3, AAC/M4A, FLAC,
// WMA...), as stereo float at the rate asked for (resampled here with the engine's Lagrange, not
// left to Windows). An engine::AudioOpener for the pads and the tape.

#include "faider/engine/Players.h"

#include <memory>
#include <string>

namespace faider::windows {

std::unique_ptr<engine::AudioReader> openAudioFile(const std::string& path, double sampleRate, std::string& error);

}  // namespace faider::windows
