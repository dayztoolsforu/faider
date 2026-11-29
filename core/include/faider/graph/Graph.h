#pragma once

// The routing graph: what is connected to what. It is a value: edits make a new graph, all of a
// batch or none of it, and a graph that exists has passed every rule below. The audio thread never
// sees it; it runs a Plan compiled from it (Plan.h).
//
// Rules:
//   Source  -> Channel | Bus | Output   (a channel has at most one source; a bus or an output
//                                        mixes as many as feed it)
//   Channel -> Bus | Output
//   Bus     -> Bus | Output       (no cycles)
//   Output  -> nothing
//   Keys (sidechains): any node but an Output -> any node but a Source, one per node; they count
//   for the run order and for cycles.
//   No self-loops, no duplicate edges, 1..kMaxChannels channels, and the two ends of an edge have
//   the same channel count or one of them is mono.

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace faider::graph {

inline constexpr uint32_t kMaxChannels = 8;
inline constexpr uint32_t kMaxLatencyFrames = 1u << 20;

enum class NodeKind : uint8_t { Source, Channel, Bus, Output };

struct NodeId {
    uint32_t value = 0;  // 0 is never a valid id
    auto operator<=>(const NodeId&) const = default;
};

struct Node {
    NodeId id;
    NodeKind kind = NodeKind::Channel;
    std::string name;
    uint32_t channels = 2;
    uint32_t latencyFrames = 0;  // what the node's modifier stack reports
    std::string deviceKey;       // Source / Output: the device's stable id (devices/DeviceControl.h)
};

struct Edge {
    NodeId from;
    NodeId to;
    bool key = false;  // a sidechain key: orders the run and feeds to's detectors; not mixed in
    bool operator==(const Edge&) const = default;
};

struct AddNode { Node node; };
struct RemoveNode { NodeId id; };  // also removes the node's edges
struct Connect { NodeId from; NodeId to; };
struct Disconnect { NodeId from; NodeId to; };
struct SetLatency { NodeId id; uint32_t frames = 0; };
// A sidechain key: from's sound (after its stack) to to's stack's detectors. One key per node.
struct ConnectKey { NodeId from; NodeId to; };
struct DisconnectKey { NodeId from; NodeId to; };
struct Rename { NodeId id; std::string name; };
using Edit = std::variant<AddNode, RemoveNode, Connect, Disconnect, SetLatency, ConnectKey, DisconnectKey, Rename>;

enum class Error : uint8_t {
    BadId,
    IdInUse,
    EmptyName,
    BadChannelCount,
    BadLatency,
    UnknownNode,
    UnknownEdge,
    SelfLoop,
    NotAllowed,
    DuplicateEdge,
    ChannelHasSource,
    ChannelMismatch,
    Cycle,
    KeyInUse,
};

struct Rejection {
    Error error = Error::BadId;
    size_t editIndex = 0;  // which edit of the batch was refused
};

const char* toString(NodeKind kind);
const char* toString(Error error);
bool canConnect(NodeKind from, NodeKind to);
// Keys: from anything but an Output, to anything with a stack (not a Source).
bool canKey(NodeKind from, NodeKind to);
bool channelsCompatible(uint32_t from, uint32_t to);

template <class T>
class Result {
public:
    static Result success(T value) { Result r; r.value_.emplace(std::move(value)); return r; }
    static Result failure(Rejection rejection) { Result r; r.rejection_ = rejection; return r; }
    bool succeeded() const { return value_.has_value(); }
    const T& value() const { return *value_; }
    T& value() { return *value_; }
    const Rejection& rejection() const { return rejection_; }

private:
    std::optional<T> value_;
    Rejection rejection_{};
};

class Graph {
public:
    // Applies the edits in order to a copy. Every rule holds after each edit, or the result is a
    // Rejection naming the first edit that broke one and this graph is untouched.
    Result<Graph> apply(const std::vector<Edit>& edits) const;

    // Builds a graph from stored parts (a saved session) under the same rules.
    static Result<Graph> build(const std::vector<Node>& nodes, const std::vector<Edge>& edges);

    const std::vector<Node>& nodes() const { return nodes_; }
    const std::vector<Edge>& edges() const { return edges_; }
    const Node* find(NodeId id) const;
    bool hasEdge(NodeId from, NodeId to) const;  // an audio edge
    std::optional<NodeId> keyOf(NodeId to) const;

private:
    std::optional<Error> applyOne(const Edit& edit);
    Node* findMutable(NodeId id);
    bool reaches(NodeId from, NodeId target) const;

    std::vector<Node> nodes_;
    std::vector<Edge> edges_;
};

}  // namespace faider::graph
