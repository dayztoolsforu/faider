#include "faider/engine/Recorder.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#ifdef _WIN32
#include <cwchar>
#endif

namespace faider::engine {

namespace {
constexpr uint32_t kHeader = 58;  // RIFF(12) + fmt (8+18) + fact (8+4) + data (8)
constexpr uint64_t kMaxData = 0xFFFFFFFFull - kHeader;

void put32(std::FILE* f, uint32_t v) { std::fwrite(&v, 4, 1, f); }
void put16(std::FILE* f, uint16_t v) { std::fwrite(&v, 2, 1, f); }

std::FILE* openForWriting(const std::string& path) {
#ifdef _WIN32
    // UTF-8 to UTF-16 by hand (core has no Windows headers).
    std::wstring w;
    for (size_t i = 0; i < path.size();) {
        const auto c = static_cast<unsigned char>(path[i]);
        uint32_t cp = c;
        size_t n = 1;
        if (c >= 0xF0) cp = c & 0x07, n = 4;
        else if (c >= 0xE0) cp = c & 0x0F, n = 3;
        else if (c >= 0xC0) cp = c & 0x1F, n = 2;
        for (size_t k = 1; k < n && i + k < path.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(path[i + k]) & 0x3F);
        i += n;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            w += static_cast<wchar_t>(0xD800 + (cp >> 10));
            w += static_cast<wchar_t>(0xDC00 + (cp & 0x3FF));
        } else {
            w += static_cast<wchar_t>(cp);
        }
    }
    std::FILE* f = nullptr;
    return _wfopen_s(&f, w.c_str(), L"wb") == 0 ? f : nullptr;
#else
    return std::fopen(path.c_str(), "wb");
#endif
}
}  // namespace

bool Recorder::start(const std::string& path, uint32_t channels, double sampleRate, std::string& error) {
    stop();
    if (channels == 0 || channels > graph::kMaxChannels || !(sampleRate > 0.0)) {
        error = "nothing to record (no channels)";
        return false;
    }
    file_ = openForWriting(path);
    if (!file_) {
        error = "couldn't write " + path;
        return false;
    }
    path_ = path;
    channels_ = channels;
    rate_ = sampleRate;
    capacity_ = static_cast<size_t>(sampleRate * 4.0);  // 4 s of slack for a slow disk
    ring_.assign(capacity_ * channels, 0.0f);
    head_ = tail_ = written_ = dropped_ = 0;
    std::vector<char> blank(kHeader, 0);
    std::fwrite(blank.data(), 1, blank.size(), file_);  // filled in as it finishes
    finishHeader();
    stopping_ = false;
    running_ = true;
    thread_ = std::thread([this] { writer(); });
    return true;
}

void Recorder::write(const float* const* ch, uint32_t numChannels, uint32_t frames) noexcept {
    if (!running_.load(std::memory_order_acquire) || stopping_.load(std::memory_order_acquire)) return;
    const uint64_t head = head_.load(std::memory_order_relaxed), tail = tail_.load(std::memory_order_acquire);
    if (head - tail + frames > capacity_) {
        dropped_ += frames;
        return;
    }
    for (uint32_t i = 0; i < frames; ++i) {
        float* frame = ring_.data() + ((head + i) % capacity_) * channels_;
        for (uint32_t c = 0; c < channels_; ++c) frame[c] = c < numChannels ? ch[c][i] : 0.0f;
    }
    head_.store(head + frames, std::memory_order_release);
}

void Recorder::writer() {
    std::vector<float> chunk;
    for (;;) {
        const uint64_t tail = tail_.load(std::memory_order_relaxed), head = head_.load(std::memory_order_acquire);
        const uint64_t ready = head - tail;
        if (ready == 0) {
            if (stopping_.load()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        uint64_t n = std::min<uint64_t>(ready, capacity_ - tail % capacity_);  // up to the ring's end
        const uint64_t room = (kMaxData / (4ull * channels_)) - written_.load();
        n = std::min(n, room);
        if (n > 0) {
            std::fwrite(ring_.data() + (tail % capacity_) * channels_, sizeof(float) * channels_, static_cast<size_t>(n), file_);
            written_ += n;
            tail_.store(tail + n, std::memory_order_release);
        }
        if (room <= n) {  // 4 GB: the WAV is full
            stopping_ = true;
            break;
        }
    }
}

void Recorder::finishHeader() {
    const uint64_t dataBytes = written_.load() * 4ull * channels_;
    const uint16_t blockAlign = static_cast<uint16_t>(4 * channels_);
    std::fseek(file_, 0, SEEK_SET);
    std::fwrite("RIFF", 1, 4, file_);
    put32(file_, static_cast<uint32_t>(kHeader - 8 + dataBytes));
    std::fwrite("WAVEfmt ", 1, 8, file_);
    put32(file_, 18);
    put16(file_, 3);  // IEEE float
    put16(file_, static_cast<uint16_t>(channels_));
    put32(file_, static_cast<uint32_t>(rate_));
    put32(file_, static_cast<uint32_t>(rate_) * blockAlign);
    put16(file_, blockAlign);
    put16(file_, 32);
    put16(file_, 0);
    std::fwrite("fact", 1, 4, file_);
    put32(file_, 4);
    put32(file_, static_cast<uint32_t>(written_.load()));
    std::fwrite("data", 1, 4, file_);
    put32(file_, static_cast<uint32_t>(dataBytes));
    std::fseek(file_, 0, SEEK_END);
}

void Recorder::stop() {
    if (!running_.load()) return;
    stopping_ = true;
    if (thread_.joinable()) thread_.join();
    finishHeader();
    std::fclose(file_);
    file_ = nullptr;
    running_ = false;
}

// ---------------------------------------------------------------- instant replay

ReplayBuffer::ReplayBuffer(uint32_t channels, double sampleRate, double seconds)
    : channels_(std::max<uint32_t>(1, channels)), rate_(sampleRate), seconds_(seconds),
      capacity_(static_cast<size_t>((seconds + 2.0) * sampleRate)), ring_(capacity_ * channels_, 0.0f) {}

void ReplayBuffer::write(const float* const* ch, uint32_t numChannels, uint32_t frames) noexcept {
    if (numChannels == 0) return;
    const uint64_t w = written_.load(std::memory_order_relaxed);
    for (uint32_t i = 0; i < frames; ++i) {
        float* frame = &ring_[((w + i) % capacity_) * channels_];
        for (uint32_t c = 0; c < channels_; ++c) frame[c] = ch[std::min(c, numChannels - 1)][i];
    }
    written_.store(w + frames, std::memory_order_release);
}

double ReplayBuffer::filled() const {
    return std::min(seconds_, static_cast<double>(written_.load(std::memory_order_acquire)) / rate_);
}

bool ReplayBuffer::save(const std::string& path, double& savedSeconds, std::string& error) const {
    const uint64_t w = written_.load(std::memory_order_acquire);
    const uint64_t keep = std::min<uint64_t>(w, static_cast<uint64_t>(seconds_ * rate_));
    if (keep == 0) {
        error = "nothing kept yet";
        return false;
    }
    std::vector<float> data(static_cast<size_t>(keep) * channels_);
    for (uint64_t i = 0; i < keep; ++i) {
        const float* frame = &ring_[((w - keep + i) % capacity_) * channels_];
        std::copy(frame, frame + channels_, &data[static_cast<size_t>(i) * channels_]);
    }
    std::FILE* f = openForWriting(path);
    if (!f) {
        error = "couldn't write " + path;
        return false;
    }
    const auto blockAlign = static_cast<uint16_t>(channels_ * 4);
    const uint64_t dataBytes = keep * blockAlign;
    std::fwrite("RIFF", 1, 4, f);
    put32(f, static_cast<uint32_t>(kHeader - 8 + dataBytes));
    std::fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 18);
    put16(f, 3);  // IEEE float
    put16(f, static_cast<uint16_t>(channels_));
    put32(f, static_cast<uint32_t>(rate_));
    put32(f, static_cast<uint32_t>(rate_) * blockAlign);
    put16(f, blockAlign);
    put16(f, 32);
    put16(f, 0);
    std::fwrite("fact", 1, 4, f);
    put32(f, 4);
    put32(f, static_cast<uint32_t>(keep));
    std::fwrite("data", 1, 4, f);
    put32(f, static_cast<uint32_t>(dataBytes));
    const bool ok = std::fwrite(data.data(), 4, data.size(), f) == data.size();
    std::fclose(f);
    if (!ok) {
        error = "couldn't write all of " + path;
        return false;
    }
    savedSeconds = static_cast<double>(keep) / rate_;
    return true;
}

}  // namespace faider::engine