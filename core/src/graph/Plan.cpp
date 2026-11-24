#include "faider/graph/Plan.h"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace faider::graph {

const PlanStep* Plan::find(NodeId id) const {
    auto it = std::find_if(steps.begin(), steps.end(), [id](const PlanStep& s) { return s.id == id; });
    return it == steps.end() ? nullptr : &*it;
}

Plan compile(const Graph& graph) {
    const auto& nodes = graph.nodes();
    const auto& edges = graph.edges();

    std::unordered_map<uint32_t, size_t> nodeIndex;
    for (size_t i = 0; i < nodes.size(); ++i) nodeIndex[nodes[i].id.value] = i;

    std::vector<std::vector<size_t>> outgoing(nodes.size());
    std::vector<std::vector<size_t>> incoming(nodes.size());
    std::vector<size_t> pending(nodes.size(), 0);
    std::vector<int64_t> keyFrom(nodes.size(), -1);
    for (const Edge& e : edges) {
        size_t from = nodeIndex.at(e.from.value);
        size_t to = nodeIndex.at(e.to.value);
        outgoing[from].push_back(to);  // keys order the run too
        if (e.key) keyFrom[to] = static_cast<int64_t>(from);
        else incoming[to].push_back(from);
        ++pending[to];
    }

    std::set<std::pair<uint32_t, size_t>> ready;  // (id, node index): lowest id first
    for (size_t i = 0; i < nodes.size(); ++i)
        if (pending[i] == 0) ready.insert({nodes[i].id.value, i});

    std::vector<size_t> order;
    order.reserve(nodes.size());
    while (!ready.empty()) {
        size_t at = ready.begin()->second;
        ready.erase(ready.begin());
        order.push_back(at);
        for (size_t next : outgoing[at])
            if (--pending[next] == 0) ready.insert({nodes[next].id.value, next});
    }
    if (order.size() != nodes.size())
        throw std::logic_error("compile: graph has a cycle (Graph's rules were bypassed)");

    std::vector<uint32_t> stepOf(nodes.size(), 0);
    for (size_t s = 0; s < order.size(); ++s) stepOf[order[s]] = static_cast<uint32_t>(s);

    Plan plan;
    plan.steps.reserve(order.size());
    for (size_t nodeAt : order) {
        const Node& node = nodes[nodeAt];
        PlanStep step;
        step.id = node.id;
        step.kind = node.kind;
        step.channels = node.channels;
        step.latencyFrames = node.latencyFrames;
        if (keyFrom[nodeAt] >= 0) step.keyStep = static_cast<int32_t>(stepOf[static_cast<size_t>(keyFrom[nodeAt])]);

        std::vector<size_t> inputs = incoming[nodeAt];
        std::sort(inputs.begin(), inputs.end(), [&](size_t a, size_t b) { return stepOf[a] < stepOf[b]; });

        auto readyAt = [&](size_t input) {
            const PlanStep& in = plan.steps[stepOf[input]];
            return in.arrivalFrames + in.latencyFrames;
        };
        for (size_t input : inputs) step.arrivalFrames = std::max(step.arrivalFrames, readyAt(input));
        for (size_t input : inputs) {
            PlanInput pi;
            pi.step = stepOf[input];
            pi.delayFrames = step.arrivalFrames - readyAt(input);
            uint32_t from = nodes[input].channels;
            pi.rule = from == node.channels ? MixRule::Direct
                    : from == 1             ? MixRule::MonoToMulti
                                            : MixRule::MultiToMono;
            step.inputs.push_back(pi);
        }
        plan.maxLatencyFrames = std::max(plan.maxLatencyFrames, step.arrivalFrames + step.latencyFrames);
        plan.steps.push_back(std::move(step));
    }
    return plan;
}

}  // namespace faider::graph
