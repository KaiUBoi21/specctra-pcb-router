#include "router/sexpr.hpp"

#include <cmath>
#include <cstdlib>

namespace router {

std::string_view Node::head() const {
    return list && !children.empty() && !children[0].list ? std::string_view(children[0].text) : std::string_view();
}

const Node* Node::find(std::string_view name) const {
    for (const Node& c : children)
        if (c.head() == name) return &c;
    return nullptr;
}

const Node& Node::get(std::string_view name) const {
    if (const Node* n = find(name)) return *n;
    throw ParseError("line " + std::to_string(line) + ": (" + std::string(head()) + ") has no (" + std::string(name) + ")");
}

const std::string& Node::at(std::size_t i) const {
    if (i >= children.size() || children[i].list)
        throw ParseError("line " + std::to_string(line) + ": (" + std::string(head()) + ") is missing a value");
    return children[i].text;
}

double Node::number(std::size_t i) const {
    const std::string& s = at(i);
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end || !std::isfinite(v))
        throw ParseError("line " + std::to_string(line) + ": expected a number, got '" + s + "'");
    return v;
}

Node parse_sexpr(std::string_view s) {
    constexpr std::string_view kSpace = " \t\r\n";
    Node root;
    root.list = true;
    std::vector<Node*> open{&root};
    int line = 1;
    std::size_t i = 0;
    const auto fail = [&](const char* what) { throw ParseError("line " + std::to_string(line) + ": " + what); };

    while (i < s.size()) {
        const char c = s[i];
        if (c == '\n') ++line;
        if (kSpace.find(c) != std::string_view::npos) {
            ++i;
        } else if (c == '(') {
            Node n;
            n.list = true;
            n.line = line;
            // Pointers stay valid: only the innermost open list ever grows.
            open.back()->children.push_back(std::move(n));
            open.push_back(&open.back()->children.back());
            ++i;
        } else if (c == ')') {
            if (open.size() == 1) fail("unexpected ')'");
            open.pop_back();
            ++i;
        } else {
            Node atom;
            atom.line = line;
            // (string_quote ") declares the quote character with a bare one.
            const bool bare_quote = open.back()->head() == "string_quote";
            if (c == '"' && !bare_quote) {
                const std::size_t end = s.find('"', i + 1);
                if (end == std::string_view::npos) fail("unterminated string");
                atom.text = s.substr(i + 1, end - i - 1);
                for (char ch : atom.text) line += ch == '\n';
                i = end + 1;
            } else {
                const std::size_t end = std::min(s.find_first_of(" \t\r\n()", i), s.size());
                atom.text = s.substr(i, end - i);
                i = end;
            }
            open.back()->children.push_back(std::move(atom));
        }
    }
    if (open.size() != 1) fail("missing ')'");
    if (root.children.size() != 1 || !root.children[0].list) fail("expected one top-level list");
    return std::move(root.children[0]);
}

std::string quoted(const std::string& s) {
    const bool plain = !s.empty() && s.find_first_of(" \t\r\n()\"-;") == std::string::npos;
    return plain ? s : '"' + s + '"';
}

}  // namespace router
