#pragma once

// Hands immutable things (Plans, the engine's Programs) from the control thread to the audio
// thread without locks, and frees an old one only once the audio thread has provably moved past it.
//
// One control thread calls publish / collect; one audio thread calls acquire at the start of each
// block and uses what it got until the block ends. Epochs only go up, and the audio thread records
// the epoch it took, so anything retired with a lower epoch can no longer be in use.

#include "faider/graph/Plan.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace faider::graph {

template <class T>  // T has a public `uint64_t epoch`
class Exchange {
public:
    Exchange() = default;
    Exchange(const Exchange&) = delete;
    Exchange& operator=(const Exchange&) = delete;
    ~Exchange() { delete current_.load(std::memory_order_acquire); }

    // Control thread. Gives it the next epoch and makes it current.
    void publish(std::unique_ptr<T> next) {
        next->epoch = ++lastEpoch_;
        T* old = current_.exchange(next.release(), std::memory_order_acq_rel);
        if (old) retired_.emplace_back(old);
    }

    // Control thread. Frees what the audio thread has finished with; returns how many.
    size_t collect() {
        const uint64_t inUse = inUse_.load(std::memory_order_acquire);
        return std::erase_if(retired_, [inUse](const std::unique_ptr<T>& p) { return p->epoch < inUse; });
    }

    // Control thread, only while the audio thread is stopped.
    size_t collectStopped() {
        size_t n = retired_.size();
        retired_.clear();
        return n;
    }

    size_t retiredCount() const { return retired_.size(); }

    // Control thread: the newest published (what the next block will use). Read-only.
    const T* latest() const { return current_.load(std::memory_order_acquire); }

    // Audio thread. Real-time safe. May return null before the first publish.
    T* acquire() noexcept {
        T* now = current_.load(std::memory_order_acquire);
        if (now) inUse_.store(now->epoch, std::memory_order_release);
        return now;
    }

private:
    std::atomic<T*> current_{nullptr};
    std::atomic<uint64_t> inUse_{0};
    uint64_t lastEpoch_ = 0;
    std::vector<std::unique_ptr<T>> retired_;
};

using PlanExchange = Exchange<Plan>;

}  // namespace faider::graph
