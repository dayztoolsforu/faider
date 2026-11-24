#pragma once

// A small Turtle (RDF) reader: enough for LV2 bundles. Prefixes (@prefix and PREFIX), IRIs (relative
// ones against a base), prefixed names, `a`, string literals (short and long, escapes, @lang,
// ^^type), numbers, booleans, blank nodes ([ ... ] and _:label), collections and comments.

#include <optional>
#include <string>
#include <vector>

namespace faider::turtle {

struct Node {
    enum class Kind { Iri, Blank, Literal } kind = Kind::Iri;
    std::string value;
    bool operator==(const Node&) const = default;
};

struct Triple {
    Node subject, predicate, object;
};

class Store {
public:
    // Parses `text` (from `baseIri`, used for relative IRIs) into the store. False, with `error`
    // set (and nothing from this text added), if it isn't valid Turtle.
    bool parse(const std::string& text, const std::string& baseIri, std::string& error);

    std::vector<Node> objects(const Node& subject, const std::string& predicate) const;
    std::optional<Node> object(const Node& subject, const std::string& predicate) const;
    std::vector<Node> subjects(const std::string& predicate, const Node& object) const;
    bool has(const Node& subject, const std::string& predicate, const Node& object) const;
    const std::vector<Triple>& triples() const { return triples_; }

private:
    std::vector<Triple> triples_;
    int blankCounter_ = 0;
};

inline Node iri(std::string v) { return {Node::Kind::Iri, std::move(v)}; }

// file:///C:/path -> C:/path (percent-escapes decoded); anything else: empty.
std::string pathOfFileIri(const std::string& fileIri);
std::string fileIriOf(const std::string& path);  // a folder ends with '/'

}  // namespace faider::turtle
