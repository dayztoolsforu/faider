#pragma once

// A Plan is a Graph compiled for the audio thread: nodes in the order to run them, each with its
// inputs, how to mix each input's channels in, and how long to delay it so every path into a node
// arrives together (latency compensation). Plans are immutable once published.

#include "faider/graph/Graph.h"

#include <cstdint>
#include <vector>

namespace faider::graph {

enum class MixRule : uint8_t {
    Direct,       // same channel count
    MonoToMulti,  // one channel copied to each
    MultiToMono,  // channels averaged into one
};

struct PlanInput {
    uint32_t step = 0;         // index into Plan::steps; always earlier than the step reading it
    uint32_t delayFrames = 0;  // added so this input lines up with the node's slowest input
    MixRule rule = MixRule::Direct;
};

struct PlanStep {
    NodeId id;
    NodeKind kind = NodeKind::Channel;
    uint32_t channels = 2;
    uint32_t latencyFrames = 0;
    uint32_t arrivalFrames = 0;  // latency from the sources to this node's input
    std::vector<PlanInput> inputs;
    int32_t keyStep = -1;  // the step whose sound keys this node's stack (always earlier), or -1
};

struct Plan {
    uint64_t epoch = 0;  // set by PlanExchange::publish
    std::vector<PlanStep> steps;
    uint32_t maxLatencyFrames = 0;  // longest source-to-output path

    const PlanStep* find(NodeId id) const;
};

// Run order: a node after all its inputs; among nodes that are ready, the lowest id first, so the
// same graph always gives the same plan.
Plan compile(const Graph& graph);

}  // namespace faider::graph
