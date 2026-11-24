#include "faider/engine/Players.h"

#include <algorithm>
#include <chrono>

namespace faider::engine {

// ---------------------------------------------------------------- pads

bool PadPlayer::push(const Command& c) {
    const uint32_t w = write_.load(std::memory_order_relaxed);
    if (w - read_.load(std::memory_order_acquire) >= queue_.size()) return false;
    queue_[w % queue_.size()] = c;
    write_.store(w + 1, std::memory_order_release);
    return true;
}

bool PadPlayer::load(uint32_t pad, const std::string& path, std::string& error) {
    if (pad >= kPads) {
        error = "no such pad";
        return false;
    }
    auto reader = opener_ ? opener_(path, rate_, error) : nullptr;
    if (!reader) {
        if (error.empty()) error = "no decoder";
        return false;
    }
    auto sample = std::make_unique<Sample>();
    std::vector<float> l(8192), r(8192);
    for (;;) {
        const uint32_t n = reader->read(l.data(), r.data(), 8192);
        if (n == 0) break;
        sample->left.insert(sample->left.end(), l.begin(), l.begin() + n);
        sample->right.insert(sample->right.end(), r.begin(), r.begin() + n);
        if (sample->left.size() > static_cast<size_t>(rate_ * 600.0)) {
            error = "longer than 10 minutes: that's a job for the tape";
            return false;
        }
    }
    if (sample->left.empty()) {
        error = path + " has no sound in it";
        return false;
    }
    if (!push({Command::Load, pad, sample.get(), 1.0f})) {
        error = "busy: try again";
        return false;
    }
    loaded_[pad] = sample.get();
    paths_[pad] = path;
    library_.push_back(std::move(sample));
    return true;
}

bool PadPlayer::trigger(uint32_t pad, float gain) {
    return pad < kPads && loaded_[pad] && push({Command::Trigger, pad, nullptr, std::clamp(gain, 0.0f, 4.0f)});
}

void PadPlayer::stop(uint32_t pad) { push({Command::Stop, pad, nullptr, 0.0f}); }

double PadPlayer::seconds(uint32_t pad) const {
    return pad < kPads && loaded_[pad] ? static_cast<double>(loaded_[pad]->left.size()) / rate_ : 0.0;
}

void PadPlayer::read(float* const* ch, uint32_t numChannels, uint32_t frames) noexcept {
    // Commands first.
    uint32_t r = read_.load(std::memory_order_relaxed);
    const uint32_t w = write_.load(std::memory_order_acquire);
    for (; r != w; ++r) {
        const Command& c = queue_[r % queue_.size()];
        if (c.kind == Command::Load) {
            for (auto& v : voices_)
                if (v.sample && v.pad == c.pad) v.sample = nullptr;  // a reloaded pad stops what it was playing
            pads_[c.pad] = c.sample;
        } else if (c.kind == Command::Trigger && pads_[c.pad]) {
            Voice* slot = nullptr;
            for (auto& v : voices_)
                if (v.sample && v.pad == c.pad) slot = &v;  // the same pad again: from the start
            for (auto& v : voices_)
                if (!slot && !v.sample) slot = &v;
            if (!slot) {  // every voice busy: the one furthest along gives way
                slot = &voices_[0];
                for (auto& v : voices_)
                    if (v.pos > slot->pos) slot = &v;
            }
            *slot = {pads_[c.pad], c.pad, 0, c.gain};
        } else if (c.kind == Command::Stop) {
            for (auto& v : voices_)
                if (c.pad >= kPads || v.pad == c.pad) v.sample = nullptr;
        }
    }
    read_.store(r, std::memory_order_release);

    uint32_t active = 0;
    for (auto& v : voices_) {
        if (!v.sample) continue;
        const size_t left = v.sample->left.size() - v.pos;
        const uint32_t n = static_cast<uint32_t>(std::min<size_t>(left, frames));
        const float* sl = v.sample->left.data() + v.pos;
        const float* sr = v.sample->right.data() + v.pos;
        for (uint32_t i = 0; i < n; ++i) {
            if (numChannels == 1) ch[0][i] += 0.5f * (sl[i] + sr[i]) * v.gain;
            else {
                ch[0][i] += sl[i] * v.gain;
                ch[1][i] += sr[i] * v.gain;
            }
        }
        v.pos += n;
        if (v.pos >= v.sample->left.size()) v.sample = nullptr;
        else ++active;
    }
    active_.store(active, std::memory_order_relaxed);
}

// ---------------------------------------------------------------- tape

TapePlayer::TapePlayer(AudioOpener opener, double sampleRate) : opener_(std::move(opener)), rate_(sampleRate) {
    capacity_ = static_cast<size_t>(sampleRate * 2.0);
    ring_.assign(capacity_ * 2, 0.0f);
    thread_ = std::thread([this] { decoder(); });
}

TapePlayer::~TapePlayer() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
}

void TapePlayer::add(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    playlist_.push_back(path);
}

void TapePlayer::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    playlist_.clear();
    ++generation_;
    playing_ = false;
    flush_ = true;
}

std::vector<std::string> TapePlayer::playlist() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return playlist_;
}

std::string TapePlayer::lastError() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
}

double TapePlayer::position() const {
    const uint64_t heard = tail_.load(), start = itemStart_.load();
    return heard > start ? static_cast<double>(heard - start) / rate_ : 0.0;
}

void TapePlayer::decoder() {
    std::vector<float> l(4096), r(4096);
    std::unique_ptr<AudioReader> reader;
    size_t item = 0;
    uint64_t generation = 0;
    while (!stop_.load()) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (generation != generation_ || skip_.exchange(false)) {
                if (generation != generation_) item = 0;
                else ++item;
                generation = generation_;
                reader.reset();
                flush_ = true;  // what's buffered isn't what comes next
            }
        }
        if (flush_.load()) {  // (the audio thread empties the ring; wait for it)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        if (!reader) {
            std::string path;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (item < playlist_.size()) path = playlist_[item];
            }
            if (path.empty()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }
            std::string error;
            reader = opener_ ? opener_(path, rate_, error) : nullptr;
            if (!reader) {
                std::lock_guard<std::mutex> lock(mutex_);
                error_ = path + ": " + error;
                ++item;  // a file that won't open is skipped
                continue;
            }
            const uint32_t m = marksWritten_.load();
            marks_[m % marks_.size()].at = head_.load();
            marks_[m % marks_.size()].item = static_cast<int>(item);
            marksWritten_.store(m + 1, std::memory_order_release);
        }
        const uint64_t head = head_.load(std::memory_order_relaxed), tail = tail_.load(std::memory_order_acquire);
        const size_t room = capacity_ - static_cast<size_t>(head - tail);
        if (room < 4096) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        const uint32_t n = reader->read(l.data(), r.data(), 4096);
        if (n == 0) {  // the end of this file: straight on to the next
            reader.reset();
            ++item;
            continue;
        }
        for (uint32_t i = 0; i < n; ++i) {
            float* frame = ring_.data() + ((head + i) % capacity_) * 2;
            frame[0] = l[i];
            frame[1] = r[i];
        }
        head_.store(head + n, std::memory_order_release);
    }
}

void TapePlayer::read(float* const* ch, uint32_t numChannels, uint32_t frames) noexcept {
    if (flush_.load(std::memory_order_acquire)) {  // the decoder starts over: drop what's buffered
        tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release);
        marksWritten_.store(0);
        current_ = -1;
        flush_.store(false, std::memory_order_release);
        return;
    }
    if (!playing_.load(std::memory_order_relaxed)) return;
    const uint64_t tail = tail_.load(std::memory_order_relaxed), head = head_.load(std::memory_order_acquire);
    const uint32_t n = static_cast<uint32_t>(std::min<uint64_t>(frames, head - tail));
    for (uint32_t i = 0; i < n; ++i) {
        const float* frame = ring_.data() + ((tail + i) % capacity_) * 2;
        if (numChannels == 1) ch[0][i] = 0.5f * (frame[0] + frame[1]);
        else {
            ch[0][i] = frame[0];
            ch[1][i] = frame[1];
        }
    }
    tail_.store(tail + n, std::memory_order_release);
    // Which item is being heard: the last mark at or before what's been played.
    const uint32_t marks = marksWritten_.load(std::memory_order_acquire);
    for (uint32_t k = marks > marks_.size() ? marks - static_cast<uint32_t>(marks_.size()) : 0; k < marks; ++k) {
        const Mark& m = marks_[k % marks_.size()];
        if (m.at.load() <= tail + n && m.item.load() != current_.load()) {
            if (k + 1 == marks || marks_[(k + 1) % marks_.size()].at.load() > tail + n) {
                current_ = m.item.load();
                itemStart_ = m.at.load();
            }
        }
    }
}

}  // namespace faider::engine
