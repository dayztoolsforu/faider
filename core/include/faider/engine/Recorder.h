#pragma once

// Records what a node passes (an engine tap) to a WAV file: 32-bit float, the node's channels, the
// engine's rate. The audio thread only copies into a lock-free ring; a writer thread empties it to
// disk. If the disk falls behind, what doesn't fit is counted as dropped, never waited for.
// A WAV stops at 4 GB (its size fields' limit); the recorder stops there by itself.

#include "faider/engine/Engine.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace faider::engine {

class Recorder : public OutputPort {
public:
    ~Recorder() override { stop(); }

    // Opens the file (UTF-8 path; replaced if it exists). Control thread.
    bool start(const std::string& path, uint32_t channels, double sampleRate, std::string& error);
    // Finishes the file. Control thread. Safe if the audio thread still calls write (it's ignored).
    void stop();

    void write(const float* const* channels, uint32_t numChannels, uint32_t frames) noexcept override;

    bool recording() const { return running_.load(); }
    const std::string& path() const { return path_; }
    uint64_t framesWritten() const { return written_.load(); }
    uint64_t framesDropped() const { return dropped_.load(); }
    double seconds() const { return rate_ > 0.0 ? static_cast<double>(written_.load()) / rate_ : 0.0; }

private:
    void writer();
    void finishHeader();

    std::string path_;
    std::FILE* file_ = nullptr;
    uint32_t channels_ = 0;
    double rate_ = 0.0;
    std::vector<float> ring_;  // interleaved
    size_t capacity_ = 0;      // in frames
    std::atomic<uint64_t> head_{0}, tail_{0};  // frames pushed / taken
    std::atomic<bool> running_{false}, stopping_{false};
    std::atomic<uint64_t> written_{0}, dropped_{0};
    std::thread thread_;
};

// Instant replay: the last `seconds` of what a node passes, always kept (a ring the audio thread
// writes into; nothing to disk). save() writes it to a WAV as the recorder's. The ring has 2 s
// spare, so what the audio thread writes while save() copies doesn't reach what's being copied.
class ReplayBuffer : public OutputPort {
public:
    ReplayBuffer(uint32_t channels, double sampleRate, double seconds);

    void write(const float* const* channels, uint32_t numChannels, uint32_t frames) noexcept override;

    double seconds() const { return seconds_; }  // how much it keeps
    double filled() const;                       // how much it has so far (up to seconds())
    uint32_t channels() const { return channels_; }
    // Control thread: what it has, to a 32-bit float WAV (UTF-8 path; replaced if it exists).
    bool save(const std::string& path, double& savedSeconds, std::string& error) const;

private:
    uint32_t channels_;
    double rate_, seconds_;
    size_t capacity_;          // in frames
    std::vector<float> ring_;  // interleaved
    std::atomic<uint64_t> written_{0};
};

}  // namespace faider::engine
