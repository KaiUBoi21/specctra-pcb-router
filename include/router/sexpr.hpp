#pragma once

#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace router {

struct ParseError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Specctra s-expression. An atom has text and no children.
struct Node {
    std::string text;
    std::vector<Node> children;
    bool list = false;
    int line = 0;

    std::string_view head() const;
    const Node* find(std::string_view name) const;  // first child list with this head
    const Node& get(std::string_view name) const;   // same, throws when absent
    const std::string& at(std::size_t i) const;     // atom i, where 0 is the head
    double number(std::size_t i) const;
};

Node parse_sexpr(std::string_view text);

// Quotes a token when Specctra syntax requires it.
std::string quoted(const std::string&);

}  // namespace router
