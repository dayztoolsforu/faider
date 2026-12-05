#include "faider/graph/Graph.h"

#include <algorithm>

namespace faider::graph {

const char* toString(NodeKind kind) {
    switch (kind) {
        case NodeKind::Source: return "Source";
        case NodeKind::Channel: return "Channel";
        case NodeKind::Bus: return "Bus";
        case NodeKind::Output: return "Output";
    }
    return "?";
}

const char* toString(Error error) {
    switch (error) {
        case Error::BadId: return "node id 0 is not valid";
        case Error::IdInUse: return "node id already in use";
        case Error::EmptyName: return "node has no name";
        case Error::BadChannelCount: return "channel count out of range";
        case Error::BadLatency: return "latency out of range";
        case Error::UnknownNode: return "no such node";
        case Error::UnknownEdge: return "no such connection";
        case Error::SelfLoop: return "a node can't feed itself";
        case Error::NotAllowed: return "that kind of node can't feed that kind";
        case Error::DuplicateEdge: return "already connected";
        case Error::ChannelHasSource: return "the channel already has a source";
        case Error::ChannelMismatch: return "channel counts differ and neither is mono";
        case Error::Cycle: return "the connection would make a loop";
        case Error::KeyInUse: return "the node already has a key";
    }
    return "?";
}

bool canConnect(NodeKind from, NodeKind to) {
    switch (from) {
        case NodeKind::Source: return to != NodeKind::Source;  // (straight to a bus or an output too)
        case NodeKind::Channel: return to == NodeKind::Bus || to == NodeKind::Output;
        case NodeKind::Bus: return to == NodeKind::Bus || to == NodeKind::Output;
        case NodeKind::Output: return false;
    }
    return false;
}

bool canKey(NodeKind, NodeKind to) { return to != NodeKind::Source; }  // (an Output too: what the speakers play, for echo cancel)

bool channelsCompatible(uint32_t from, uint32_t to) {
    return from == to || from == 1 || to == 1;
}

const Node* Graph::find(NodeId id) const {
    auto it = std::find_if(nodes_.begin(), nodes_.end(), [id](const Node& n) { return n.id == id; });
    return it == nodes_.end() ? nullptr : &*it;
}

Node* Graph::findMutable(NodeId id) {
    return const_cast<Node*>(std::as_const(*this).find(id));
}

bool Graph::hasEdge(NodeId from, NodeId to) const {
    return std::find(edges_.begin(), edges_.end(), Edge{from, to, false}) != edges_.end();
}

std::optional<NodeId> Graph::keyOf(NodeId to) const {
    for (const Edge& e : edges_)
        if (e.key && e.to == to) return e.from;
    return std::nullopt;
}

bool Graph::reaches(NodeId from, NodeId target) const {
    std::vector<NodeId> stack{from};
    std::vector<NodeId> seen;
    while (!stack.empty()) {
        NodeId at = stack.back();
        stack.pop_back();
        if (at == target) return true;
        if (std::find(seen.begin(), seen.end(), at) != seen.end()) continue;
        seen.push_back(at);
        for (const Edge& e : edges_)
            if (e.from == at) stack.push_back(e.to);
    }
    return false;
}

std::optional<Error> Graph::applyOne(const Edit& edit) {
    if (auto* add = std::get_if<AddNode>(&edit)) {
        const Node& n = add->node;
        if (n.id.value == 0) return Error::BadId;
        if (find(n.id)) return Error::IdInUse;
        if (n.name.empty()) return Error::EmptyName;
        if (n.channels < 1 || n.channels > kMaxChannels) return Error::BadChannelCount;
        if (n.latencyFrames > kMaxLatencyFrames) return Error::BadLatency;
        nodes_.push_back(n);
        return std::nullopt;
    }
    if (auto* remove = std::get_if<RemoveNode>(&edit)) {
        if (!find(remove->id)) return Error::UnknownNode;
        std::erase_if(edges_, [&](const Edge& e) { return e.from == remove->id || e.to == remove->id; });
        std::erase_if(nodes_, [&](const Node& n) { return n.id == remove->id; });
        return std::nullopt;
    }
    if (auto* connect = std::get_if<Connect>(&edit)) {
        const Node* from = find(connect->from);
        const Node* to = find(connect->to);
        if (!from || !to) return Error::UnknownNode;
        if (from->id == to->id) return Error::SelfLoop;
        if (!canConnect(from->kind, to->kind)) return Error::NotAllowed;
        if (hasEdge(from->id, to->id)) return Error::DuplicateEdge;
        if (to->kind == NodeKind::Channel &&
            std::any_of(edges_.begin(), edges_.end(), [&](const Edge& e) { return e.to == to->id && !e.key; }))
            return Error::ChannelHasSource;
        if (!channelsCompatible(from->channels, to->channels)) return Error::ChannelMismatch;
        if (reaches(to->id, from->id)) return Error::Cycle;
        edges_.push_back({from->id, to->id});
        return std::nullopt;
    }
    if (auto* disconnect = std::get_if<Disconnect>(&edit)) {
        auto it = std::find(edges_.begin(), edges_.end(), Edge{disconnect->from, disconnect->to, false});
        if (it == edges_.end()) return Error::UnknownEdge;
        edges_.erase(it);
        return std::nullopt;
    }
    if (auto* key = std::get_if<ConnectKey>(&edit)) {
        const Node* from = find(key->from);
        const Node* to = find(key->to);
        if (!from || !to) return Error::UnknownNode;
        if (from->id == to->id) return Error::SelfLoop;
        if (!canKey(from->kind, to->kind)) return Error::NotAllowed;
        if (keyOf(to->id)) return Error::KeyInUse;
        if (reaches(to->id, from->id)) return Error::Cycle;
        edges_.push_back({from->id, to->id, true});
        return std::nullopt;
    }
    if (auto* unkey = std::get_if<DisconnectKey>(&edit)) {
        auto it = std::find(edges_.begin(), edges_.end(), Edge{unkey->from, unkey->to, true});
        if (it == edges_.end()) return Error::UnknownEdge;
        edges_.erase(it);
        return std::nullopt;
    }
    if (auto* rename = std::get_if<Rename>(&edit)) {
        Node* n = findMutable(rename->id);
        if (!n) return Error::UnknownNode;
        if (rename->name.empty()) return Error::EmptyName;
        n->name = rename->name;
        return std::nullopt;
    }
    if (auto* latency = std::get_if<SetLatency>(&edit)) {
        Node* n = findMutable(latency->id);
        if (!n) return Error::UnknownNode;
        if (latency->frames > kMaxLatencyFrames) return Error::BadLatency;
        n->latencyFrames = latency->frames;
        return std::nullopt;
    }
    return Error::NotAllowed;
}

Result<Graph> Graph::apply(const std::vector<Edit>& edits) const {
    Graph next = *this;
    for (size_t i = 0; i < edits.size(); ++i)
        if (auto error = next.applyOne(edits[i])) return Result<Graph>::failure({*error, i});
    return Result<Graph>::success(std::move(next));
}

Result<Graph> Graph::build(const std::vector<Node>& nodes, const std::vector<Edge>& edges) {
    std::vector<Edit> edits;
    edits.reserve(nodes.size() + edges.size());
    for (const Node& n : nodes) edits.push_back(AddNode{n});
    for (const Edge& e : edges) {
        if (e.key) edits.push_back(ConnectKey{e.from, e.to});
        else edits.push_back(Connect{e.from, e.to});
    }
    return Graph{}.apply(edits);
}

}  // namespace faider::graph
