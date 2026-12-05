#include "Check.h"
#include "faider/graph/Graph.h"
#include "faider/graph/Plan.h"
#include "faider/graph/PlanExchange.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <thread>

using namespace faider::graph;

namespace {

Node node(uint32_t id, NodeKind kind, uint32_t channels = 2, uint32_t latency = 0) {
    return Node{NodeId{id}, kind, "n" + std::to_string(id), channels, latency, {}};
}

bool rejectedWith(const Result<Graph>& r, Error e, size_t index = 0) {
    return !r.succeeded() && r.rejection().error == e && r.rejection().editIndex == index;
}

constexpr NodeId kMic{1}, kVoice{10}, kStream{20}, kHeadphones{30};

Graph basic() {
    auto r = Graph{}.apply({
        AddNode{node(1, NodeKind::Source)},
        AddNode{node(10, NodeKind::Channel)},
        AddNode{node(20, NodeKind::Bus)},
        AddNode{node(30, NodeKind::Output)},
        Connect{kMic, kVoice},
        Connect{kVoice, kStream},
        Connect{kStream, kHeadphones},
    });
    CHECK(r.succeeded());
    return r.value();
}

void buildsAndOrders() {
    Graph g = basic();
    CHECK(g.nodes().size() == 4);
    CHECK(g.edges().size() == 3);
    Plan p = compile(g);
    CHECK(p.steps.size() == 4);
    CHECK(p.steps[0].id == kMic);
    CHECK(p.steps[1].id == kVoice);
    CHECK(p.steps[2].id == kStream);
    CHECK(p.steps[3].id == kHeadphones);
    for (size_t s = 0; s < p.steps.size(); ++s)
        for (const PlanInput& in : p.steps[s].inputs) CHECK(in.step < s);
}

void kindRules() {
    Graph g = basic();
    // A source straight into a bus or an output: allowed, as many as like (they're mixed).
    {
        auto more = g.apply({AddNode{node(2, NodeKind::Source)}, Connect{kMic, kHeadphones}, Connect{NodeId{2}, kHeadphones},
                             Connect{NodeId{2}, kStream}});
        CHECK(more.succeeded());
        if (more.succeeded()) {
            const Plan p = compile(more.value());
            for (const auto& s : p.steps)
                if (s.id == kHeadphones) CHECK(s.inputs.size() == 3);  // the bus and both sources
        }
    }
    CHECK(rejectedWith(g.apply({Connect{kHeadphones, kVoice}}), Error::NotAllowed));
    CHECK(rejectedWith(g.apply({AddNode{node(3, NodeKind::Source)}, Connect{NodeId{3}, kMic}}), Error::NotAllowed, 1));
    CHECK(rejectedWith(g.apply({Connect{kHeadphones, kStream}}), Error::NotAllowed));
    CHECK(rejectedWith(g.apply({Connect{kStream, kVoice}}), Error::NotAllowed));
    CHECK(rejectedWith(g.apply({AddNode{node(11, NodeKind::Channel)}, Connect{kVoice, NodeId{11}}}),
                       Error::NotAllowed, 1));
    CHECK(rejectedWith(g.apply({Connect{kVoice, kVoice}}), Error::SelfLoop));
    CHECK(rejectedWith(g.apply({Connect{kVoice, kStream}}), Error::DuplicateEdge));
    CHECK(rejectedWith(g.apply({Connect{kVoice, NodeId{99}}}), Error::UnknownNode));
    CHECK(rejectedWith(g.apply({Disconnect{kMic, kStream}}), Error::UnknownEdge));
}

void nodeRules() {
    Graph g = basic();
    CHECK(rejectedWith(g.apply({AddNode{node(0, NodeKind::Bus)}}), Error::BadId));
    CHECK(rejectedWith(g.apply({AddNode{node(10, NodeKind::Bus)}}), Error::IdInUse));
    CHECK(rejectedWith(g.apply({AddNode{node(40, NodeKind::Bus, 0)}}), Error::BadChannelCount));
    CHECK(rejectedWith(g.apply({AddNode{node(40, NodeKind::Bus, kMaxChannels + 1)}}), Error::BadChannelCount));
    Node unnamed = node(40, NodeKind::Bus);
    unnamed.name.clear();
    CHECK(rejectedWith(g.apply({AddNode{unnamed}}), Error::EmptyName));
    CHECK(rejectedWith(g.apply({SetLatency{kVoice, kMaxLatencyFrames + 1}}), Error::BadLatency));
}

void oneSourcePerChannel() {
    Graph g = basic();
    CHECK(rejectedWith(g.apply({AddNode{node(2, NodeKind::Source)}, Connect{NodeId{2}, kVoice}}),
                       Error::ChannelHasSource, 1));
    // After disconnecting the first source, the second is accepted.
    CHECK(g.apply({AddNode{node(2, NodeKind::Source)}, Disconnect{kMic, kVoice}, Connect{NodeId{2}, kVoice}})
              .succeeded());
}

void channelCounts() {
    Graph g = basic();
    CHECK(rejectedWith(g.apply({AddNode{node(31, NodeKind::Output, 6)}, Connect{kStream, NodeId{31}}}),
                       Error::ChannelMismatch, 1));
    auto r = g.apply({
        AddNode{node(2, NodeKind::Source, 1)},
        AddNode{node(11, NodeKind::Channel, 2)},
        AddNode{node(31, NodeKind::Output, 1)},
        Connect{NodeId{2}, NodeId{11}},
        Connect{kStream, NodeId{31}},
    });
    CHECK(r.succeeded());
    Plan p = compile(r.value());
    CHECK(p.find(NodeId{11})->inputs[0].rule == MixRule::MonoToMulti);
    CHECK(p.find(NodeId{31})->inputs[0].rule == MixRule::MultiToMono);
    CHECK(p.find(kStream)->inputs[0].rule == MixRule::Direct);
}

void noCycles() {
    Graph g = basic();
    auto r = g.apply({
        AddNode{node(21, NodeKind::Bus)},
        AddNode{node(22, NodeKind::Bus)},
        Connect{kStream, NodeId{21}},
        Connect{NodeId{21}, NodeId{22}},
        Connect{NodeId{22}, kStream},
    });
    CHECK(rejectedWith(r, Error::Cycle, 4));
}

void batchesAreAtomic() {
    Graph g = basic();
    auto r = g.apply({AddNode{node(40, NodeKind::Bus)}, Connect{kVoice, NodeId{40}}, Connect{kHeadphones, kVoice}});
    CHECK(rejectedWith(r, Error::NotAllowed, 2));
    CHECK(g.nodes().size() == 4);
    CHECK(g.find(NodeId{40}) == nullptr);
    CHECK(g.edges().size() == 3);
}

void removingNodeRemovesEdges() {
    auto r = basic().apply({RemoveNode{kStream}});
    CHECK(r.succeeded());
    CHECK(r.value().edges().size() == 1);
    CHECK(r.value().hasEdge(kMic, kVoice));
    CHECK(rejectedWith(basic().apply({RemoveNode{NodeId{99}}}), Error::UnknownNode));
}

void latencyCompensation() {
    // Two channels into one bus: the slower path sets the bus's arrival, the faster is delayed.
    auto r = Graph{}.apply({
        AddNode{node(1, NodeKind::Source)},
        AddNode{node(2, NodeKind::Source)},
        AddNode{node(10, NodeKind::Channel, 2, 64)},
        AddNode{node(11, NodeKind::Channel, 2, 0)},
        AddNode{node(20, NodeKind::Bus, 2, 128)},
        AddNode{node(30, NodeKind::Output)},
        Connect{NodeId{1}, NodeId{10}},
        Connect{NodeId{2}, NodeId{11}},
        Connect{NodeId{10}, NodeId{20}},
        Connect{NodeId{11}, NodeId{20}},
        Connect{NodeId{20}, NodeId{30}},
        Connect{NodeId{11}, NodeId{30}},
    });
    CHECK(r.succeeded());
    Plan p = compile(r.value());
    const PlanStep* bus = p.find(NodeId{20});
    CHECK(bus->arrivalFrames == 64);
    for (const PlanInput& in : bus->inputs)
        CHECK(in.delayFrames == (p.steps[in.step].id == NodeId{10} ? 0u : 64u));
    const PlanStep* out = p.find(NodeId{30});
    CHECK(out->arrivalFrames == 192);
    for (const PlanInput& in : out->inputs)
        CHECK(in.delayFrames == (p.steps[in.step].id == NodeId{20} ? 0u : 192u));
    CHECK(p.maxLatencyFrames == 192);

    // A latency change is an edit like any other and the plan follows it.
    auto changed = r.value().apply({SetLatency{NodeId{10}, 0}});
    CHECK(changed.succeeded());
    CHECK(compile(changed.value()).maxLatencyFrames == 128);
}

void deterministic() {
    // The same graph built in a different order gives the same plan.
    std::vector<Node> nodes{node(30, NodeKind::Output), node(10, NodeKind::Channel), node(1, NodeKind::Source),
                            node(11, NodeKind::Channel), node(2, NodeKind::Source)};
    std::vector<Edge> edges{{NodeId{11}, NodeId{30}}, {NodeId{1}, NodeId{10}}, {NodeId{10}, NodeId{30}},
                            {NodeId{2}, NodeId{11}}};
    auto a = Graph::build(nodes, edges);
    std::reverse(nodes.begin(), nodes.end());
    std::reverse(edges.begin(), edges.end());
    auto b = Graph::build(nodes, edges);
    CHECK(a.succeeded() && b.succeeded());
    Plan pa = compile(a.value()), pb = compile(b.value());
    CHECK(pa.steps.size() == pb.steps.size());
    for (size_t i = 0; i < pa.steps.size(); ++i) CHECK(pa.steps[i].id == pb.steps[i].id);
    CHECK(pa.steps[0].id == NodeId{1});

    // A stored graph that breaks a rule is refused on load.
    CHECK(rejectedWith(Graph::build({node(1, NodeKind::Source), node(30, NodeKind::Output)}, {{NodeId{30}, NodeId{1}}}),
                       Error::NotAllowed, 2));
}

void keys() {
    constexpr NodeId kOther{11}, kOtherSource{2};
    auto r = basic().apply({AddNode{node(2, NodeKind::Source)}, AddNode{node(11, NodeKind::Channel)}, Connect{kOtherSource, kOther},
                            ConnectKey{kVoice, kOther}});
    CHECK(r.succeeded());
    Graph g = r.value();
    CHECK(g.keyOf(kOther) == kVoice);
    CHECK(!g.keyOf(kVoice));
    CHECK(rejectedWith(g.apply({ConnectKey{kStream, kOther}}), Error::KeyInUse));
    CHECK(rejectedWith(g.apply({ConnectKey{kHeadphones, kVoice}}), Error::Cycle));  // from an Output it feeds
    CHECK(g.apply({DisconnectKey{kVoice, kOther}, ConnectKey{kHeadphones, kOther}}).succeeded());  // an Output: what it plays (echo cancel)
    CHECK(rejectedWith(g.apply({ConnectKey{kVoice, kMic}}), Error::NotAllowed));         // to a Source
    CHECK(rejectedWith(g.apply({ConnectKey{kVoice, kVoice}}), Error::SelfLoop));
    CHECK(rejectedWith(g.apply({ConnectKey{kOther, kVoice}}), Error::Cycle));            // keys count for loops
    CHECK(rejectedWith(g.apply({DisconnectKey{kStream, kOther}}), Error::UnknownEdge));
    CHECK(!g.hasEdge(kVoice, kOther));  // a key isn't an audio edge

    // A key into a channel doesn't count as its source.
    auto unsourced = basic().apply({AddNode{node(12, NodeKind::Channel)}, ConnectKey{kVoice, NodeId{12}}, Connect{kMic, NodeId{12}}});
    CHECK(unsourced.succeeded());

    // The plan runs the key's node first and doesn't mix it in or count it for latency.
    auto slow = g.apply({SetLatency{kVoice, 500}});
    Plan p = compile(slow.value());
    const PlanStep* other = p.find(kOther);
    CHECK(other->keyStep >= 0 && p.steps[static_cast<size_t>(other->keyStep)].id == kVoice);
    CHECK(static_cast<size_t>(other->keyStep) < static_cast<size_t>(other - p.steps.data()));
    CHECK(other->inputs.size() == 1 && other->arrivalFrames == 0);
    CHECK(p.find(kVoice)->keyStep == -1);

    auto unkeyed = g.apply({DisconnectKey{kVoice, kOther}});
    CHECK(unkeyed.succeeded() && !unkeyed.value().keyOf(kOther));
    auto removed = g.apply({RemoveNode{kVoice}});
    CHECK(removed.succeeded() && !removed.value().keyOf(kOther));

    // Saved and loaded: the key survives.
    auto loaded = Graph::build(g.nodes(), g.edges());
    CHECK(loaded.succeeded() && loaded.value().keyOf(kOther) == kVoice);
}

void exchangeFreesOnlyFinishedPlans() {
    PlanExchange ex;
    CHECK(ex.acquire() == nullptr);
    ex.publish(std::make_unique<Plan>(compile(basic())));
    const Plan* first = ex.acquire();
    CHECK(first && first->epoch == 1);

    ex.publish(std::make_unique<Plan>(compile(basic())));
    CHECK(ex.retiredCount() == 1);
    CHECK(ex.collect() == 0);  // the audio thread may still be on epoch 1
    const Plan* second = ex.acquire();
    CHECK(second && second->epoch == 2);
    CHECK(ex.collect() == 1);
    CHECK(ex.retiredCount() == 0);

    ex.publish(std::make_unique<Plan>(compile(basic())));
    CHECK(ex.collectStopped() == 1);
}

void exchangeUnderLoad() {
    PlanExchange ex;
    ex.publish(std::make_unique<Plan>(compile(basic())));
    std::atomic<bool> stop{false};
    std::atomic<bool> ok{true};
    std::thread audio([&] {
        uint64_t last = 0;
        while (!stop.load()) {
            const Plan* p = ex.acquire();
            if (!p || p->epoch < last || p->steps.size() != 4 || p->steps[3].id != kHeadphones) ok = false;
            last = p ? p->epoch : last;
        }
    });
    for (int i = 0; i < 2000; ++i) {
        ex.publish(std::make_unique<Plan>(compile(basic())));
        ex.collect();
    }
    stop = true;
    audio.join();
    CHECK(ok.load());
    ex.acquire();
    ex.collect();
    CHECK(ex.retiredCount() == 0);
}

}  // namespace

int main() {
    buildsAndOrders();
    kindRules();
    nodeRules();
    oneSourcePerChannel();
    channelCounts();
    noCycles();
    batchesAreAtomic();
    removingNodeRemovesEdges();
    latencyCompensation();
    deterministic();
    keys();
    exchangeFreesOnlyFinishedPlans();
    exchangeUnderLoad();
    return finish("GraphTest");
}
