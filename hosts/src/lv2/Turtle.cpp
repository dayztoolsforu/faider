#include "Turtle.h"

#include <cctype>
#include <cstdio>
#include <map>
#include <stdexcept>

namespace faider::turtle {

namespace {

constexpr const char* kRdf = "http://www.w3.org/1999/02/22-rdf-syntax-ns#";

struct Parser {
    const std::string& s;
    size_t i = 0;
    std::string base;
    std::map<std::string, std::string> prefixes;
    std::vector<Triple>& out;
    int& blanks;

    [[noreturn]] void fail(const std::string& why) {
        size_t line = 1;
        for (size_t k = 0; k < i && k < s.size(); ++k)
            if (s[k] == '\n') ++line;
        throw std::runtime_error("line " + std::to_string(line) + ": " + why);
    }
    bool end() const { return i >= s.size(); }
    char peek(size_t ahead = 0) const { return i + ahead < s.size() ? s[i + ahead] : '\0'; }
    void space() {
        while (!end()) {
            if (std::isspace(static_cast<unsigned char>(s[i]))) ++i;
            else if (s[i] == '#') {
                while (!end() && s[i] != '\n') ++i;
            } else break;
        }
    }
    void expect(char c) {
        space();
        if (peek() != c) fail(std::string("expected '") + c + "'");
        ++i;
    }
    bool take(char c) {
        space();
        if (peek() == c) {
            ++i;
            return true;
        }
        return false;
    }
    bool keyword(const char* word) {
        space();
        size_t n = 0;
        while (word[n]) ++n;
        if (s.compare(i, n, word) != 0) return false;
        const char after = peek(n);
        if (std::isalnum(static_cast<unsigned char>(after)) || after == '_' || after == ':') return false;
        i += n;
        return true;
    }

    std::string resolve(const std::string& ref) {
        const size_t colon = ref.find(':');
        const size_t slash = ref.find('/');
        if (colon != std::string::npos && (slash == std::string::npos || colon < slash)) return ref;  // absolute
        if (ref.empty()) return base;
        if (ref[0] == '#') return base.substr(0, base.find('#')) + ref;
        return base.substr(0, base.rfind('/') + 1) + ref;
    }

    std::string iriRef() {
        expect('<');
        std::string v;
        while (!end() && s[i] != '>') v += s[i++];
        if (end()) fail("unterminated IRI");
        ++i;
        return resolve(v);
    }

    std::string name() {
        std::string v;
        while (!end()) {
            const char c = s[i];
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || static_cast<unsigned char>(c) >= 0x80) v += s[i++];
            else if (c == '.' && i + 1 < s.size() &&
                     (std::isalnum(static_cast<unsigned char>(s[i + 1])) || s[i + 1] == '_' || s[i + 1] == '-'))
                v += s[i++];  // a dot inside a name, never at its end
            else break;
        }
        return v;
    }

    Node prefixed() {
        const std::string prefix = name();
        if (peek() != ':') fail("expected a term, found '" + prefix + "'");
        ++i;
        const std::string local = name();
        auto it = prefixes.find(prefix);
        if (it == prefixes.end()) fail("unknown prefix '" + prefix + ":'");
        return iri(it->second + local);
    }

    Node blank() { return {Node::Kind::Blank, "_:b" + std::to_string(++blanks)}; }

    std::string escaped() {
        const char c = s[i++];
        switch (c) {
            case 't': return "\t";
            case 'n': return "\n";
            case 'r': return "\r";
            case 'b': return "\b";
            case 'f': return "\f";
            case '"': return "\"";
            case '\'': return "'";
            case '\\': return "\\";
            case 'u':
            case 'U': {
                const size_t n = c == 'u' ? 4 : 8;
                if (i + n > s.size()) fail("bad escape");
                const unsigned long cp = std::stoul(s.substr(i, n), nullptr, 16);
                i += n;
                std::string u;
                if (cp < 0x80) u += static_cast<char>(cp);
                else if (cp < 0x800) {
                    u += static_cast<char>(0xC0 | (cp >> 6));
                    u += static_cast<char>(0x80 | (cp & 0x3F));
                } else if (cp < 0x10000) {
                    u += static_cast<char>(0xE0 | (cp >> 12));
                    u += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                    u += static_cast<char>(0x80 | (cp & 0x3F));
                } else {
                    u += static_cast<char>(0xF0 | (cp >> 18));
                    u += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                    u += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                    u += static_cast<char>(0x80 | (cp & 0x3F));
                }
                return u;
            }
            default: fail("bad escape");
        }
    }

    Node literal() {
        const char q = s[i];
        const bool longForm = peek(1) == q && peek(2) == q;
        i += longForm ? 3 : 1;
        std::string v;
        for (;;) {
            if (end()) fail("unterminated string");
            if (s[i] == '\\') {
                ++i;
                v += escaped();
                continue;
            }
            if (longForm) {
                if (s[i] == q && peek(1) == q && peek(2) == q) {
                    i += 3;
                    break;
                }
            } else if (s[i] == q) {
                ++i;
                break;
            } else if (s[i] == '\n') {
                fail("newline in a short string");
            }
            v += s[i++];
        }
        if (peek() == '@') {  // a language tag: dropped
            ++i;
            while (!end() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '-')) ++i;
        } else if (peek() == '^' && peek(1) == '^') {  // a datatype: read past
            i += 2;
            if (peek() == '<') iriRef();
            else prefixed();
        }
        return {Node::Kind::Literal, v};
    }

    Node number() {
        std::string v;
        if (peek() == '+' || peek() == '-') v += s[i++];
        while (!end() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.' || s[i] == 'e' || s[i] == 'E' ||
                          ((s[i] == '+' || s[i] == '-') && (s[i - 1] == 'e' || s[i - 1] == 'E')))) {
            if (s[i] == '.' && !std::isdigit(static_cast<unsigned char>(peek(1)))) break;  // the statement's end
            v += s[i++];
        }
        if (v.empty() || v == "+" || v == "-") fail("bad number");
        return {Node::Kind::Literal, v};
    }

    Node object() {
        space();
        const char c = peek();
        if (c == '<') return iri(iriRef());
        if (c == '"' || c == '\'') return literal();
        if (c == '[') {
            ++i;
            Node b = blank();
            if (!take(']')) {
                predicates(b);
                expect(']');
            }
            return b;
        }
        if (c == '(') {
            ++i;
            Node head = iri(std::string(kRdf) + "nil");
            Node last{};
            bool first = true;
            while (!take(')')) {
                Node cell = blank();
                if (first) head = cell;
                else out.push_back({last, iri(std::string(kRdf) + "rest"), cell});
                out.push_back({cell, iri(std::string(kRdf) + "first"), object()});
                last = cell;
                first = false;
            }
            if (!first) out.push_back({last, iri(std::string(kRdf) + "rest"), iri(std::string(kRdf) + "nil")});
            return head;
        }
        if (c == '_' && peek(1) == ':') {
            i += 2;
            return {Node::Kind::Blank, "_:" + name()};
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '+' || c == '-' || (c == '.' && std::isdigit(static_cast<unsigned char>(peek(1)))))
            return number();
        if (keyword("true")) return {Node::Kind::Literal, "true"};
        if (keyword("false")) return {Node::Kind::Literal, "false"};
        return prefixed();
    }

    Node verb() {
        space();
        if (peek() == 'a' && !std::isalnum(static_cast<unsigned char>(peek(1))) && peek(1) != ':' && peek(1) != '_') {
            ++i;
            return iri(std::string(kRdf) + "type");
        }
        if (peek() == '<') return iri(iriRef());
        return prefixed();
    }

    void predicates(const Node& subject) {
        for (;;) {
            const Node p = verb();
            do out.push_back({subject, p, object()});
            while (take(','));
            if (!take(';')) return;
            while (take(';')) {}
            space();
            if (peek() == '.' || peek() == ']' || end()) return;
        }
    }

    void directive(bool sparql) {
        // @prefix p: <iri> .  |  PREFIX p: <iri>  |  @base <iri> .  |  BASE <iri>
        space();
        if (sparql ? keyword("PREFIX") : keyword("prefix")) {
            space();
            const std::string p = name();
            expect(':');
            prefixes[p] = iriRef();
        } else if (sparql ? keyword("BASE") : keyword("base")) {
            base = iriRef();
        } else {
            fail("unknown directive");
        }
        if (!sparql) expect('.');
    }

    void document() {
        for (;;) {
            space();
            if (end()) return;
            if (peek() == '@') {
                ++i;
                directive(false);
                continue;
            }
            if (s.compare(i, 6, "PREFIX") == 0 || s.compare(i, 4, "BASE") == 0) {  // (directive() reads the word)
                directive(true);
                continue;
            }
            Node subject = object();
            space();
            if (subject.kind == Node::Kind::Literal) fail("a literal can't be a subject");
            if (peek() != '.') predicates(subject);
            expect('.');
        }
    }
};

}  // namespace

bool Store::parse(const std::string& text, const std::string& baseIri, std::string& error) {
    std::vector<Triple> found;
    Parser p{text, 0, baseIri, {}, found, blankCounter_};
    try {
        p.document();
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    triples_.insert(triples_.end(), found.begin(), found.end());
    return true;
}

std::vector<Node> Store::objects(const Node& subject, const std::string& predicate) const {
    std::vector<Node> out;
    for (const Triple& t : triples_)
        if (t.subject == subject && t.predicate.value == predicate) out.push_back(t.object);
    return out;
}

std::optional<Node> Store::object(const Node& subject, const std::string& predicate) const {
    for (const Triple& t : triples_)
        if (t.subject == subject && t.predicate.value == predicate) return t.object;
    return std::nullopt;
}

std::vector<Node> Store::subjects(const std::string& predicate, const Node& object) const {
    std::vector<Node> out;
    for (const Triple& t : triples_)
        if (t.predicate.value == predicate && t.object == object) {
            bool seen = false;
            for (const Node& n : out) seen = seen || n == t.subject;
            if (!seen) out.push_back(t.subject);
        }
    return out;
}

bool Store::has(const Node& subject, const std::string& predicate, const Node& object) const {
    for (const Triple& t : triples_)
        if (t.subject == subject && t.predicate.value == predicate && t.object == object) return true;
    return false;
}

std::string pathOfFileIri(const std::string& fileIri) {
    if (fileIri.rfind("file://", 0) != 0) return {};
    std::string rest = fileIri.substr(7);
    if (!rest.empty() && rest[0] == '/' && rest.size() > 2 && rest[2] == ':') rest = rest.substr(1);  // /C:/... -> C:/...
    std::string out;
    for (size_t i = 0; i < rest.size(); ++i) {
        if (rest[i] == '%' && i + 2 < rest.size()) {
            out += static_cast<char>(std::stoi(rest.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else {
            out += rest[i];
        }
    }
    return out;
}

std::string fileIriOf(const std::string& path) {
    std::string out = "file:///";
    for (char c : path) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '\\') out += '/';
        else if (std::isalnum(u) || c == '/' || c == ':' || c == '.' || c == '-' || c == '_' || c == '~' || u >= 0x80) out += c;
        else {
            char hex[4];
            std::snprintf(hex, sizeof hex, "%%%02X", u);
            out += hex;
        }
    }
    return out;
}

}  // namespace faider::turtle
