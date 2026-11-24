#pragma once

// Hands Plans from the control thread to the audio thread without locks, and frees an old plan
// only once the audio thread has provably moved past it.
//
// One control thread calls publish / collect; one audio thread calls acquire at the start of each
// block and uses that plan until the block ends. Epochs only go up, and the audio thread records the
// epoch of the plan it took, so any retired plan with a lower epoch can no longer be in use.

#include "faider/graph/Plan.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace faider::graph {

class PlanExchange {
public:
    PlanExchange() = default;
    PlanExchange(const PlanExchange&) = delete;
    PlanExchange& operator=(const PlanExchange&) = delete;
    ~PlanExchange() { delete current_.load(std::memory_order_acquire); }

    // Control thread. Gives the plan the next epoch and makes it current.
    void publish(std::unique_ptr<Plan> plan) {
        plan->epoch = ++lastEpoch_;
        Plan* old = current_.exchange(plan.release(), std::memory_order_acq_rel);
        if (old) retired_.emplace_back(old);
    }

    // Control thread. Frees retired plans the audio thread has finished with; returns how many.
    size_t collect() {
        const uint64_t inUse = inUse_.load(std::memory_order_acquire);
        return std::erase_if(retired_, [inUse](const std::unique_ptr<Plan>& p) { return p->epoch < inUse; });
    }

    // Control thread, only while the audio thread is stopped.
    size_t collectStopped() {
        size_t n = retired_.size();
        retired_.clear();
        return n;
    }

    size_t retiredCount() const { return retired_.size(); }

    // Audio thread. Real-time safe. May return null before the first publish.
    const Plan* acquire() noexcept {
        const Plan* plan = current_.load(std::memory_order_acquire);
        if (plan) inUse_.store(plan->epoch, std::memory_order_release);
        return plan;
    }

private:
    std::atomic<Plan*> current_{nullptr};
    std::atomic<uint64_t> inUse_{0};
    uint64_t lastEpoch_ = 0;
    std::vector<std::unique_ptr<Plan>> retired_;
};

}  // namespace faider::graph
