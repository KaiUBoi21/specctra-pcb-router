#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <numeric>

#include "router/board.hpp"

namespace router {

double Routing::length() const {
    double total = 0;
    for (const Wire& w : wires)
        for (std::size_t i = 1; i < w.path.size(); ++i) total += std::hypot(w.path[i].x - w.path[i - 1].x, w.path[i].y - w.path[i - 1].y);
    return total;
}

CheckReport check(const Board& board, const Routing& routing) {
    // Coordinates in the session file are rounded to 0.1 um.
    constexpr double kTolerance = 0.2;
    struct Item {
        int net, layer, group;
        double clearance;
        bool routed;
        Shape shape;
        Box box;
        std::string name;
    };
    std::vector<Item> items;
    int groups = 0;
    const auto add = [&](int net, int layer, int group, bool routed, Shape s, const std::string& name) {
        const double clearance = board.classes[net < 0 ? 0 : board.nets[net].net_class].clearance;
        const Box box = s.bounds();
        items.push_back({net, layer, group, clearance, routed, std::move(s), box, name});
    };
    for (const Pad& p : board.pads) {
        for (const auto& c : p.copper) add(p.net, c.layer, groups, false, c.shape, p.name);
        ++groups;
    }
    for (const Wire& w : routing.wires) {
        const double radius = board.classes[board.nets[w.net].net_class].width / 2;
        for (std::size_t i = 1; i < w.path.size(); ++i)
            add(w.net, w.layer, groups, true, {{w.path[i - 1], w.path[i]}, radius, false}, "track of " + board.nets[w.net].name);
        ++groups;
    }
    for (const Via& v : routing.vias) {
        const double radius = board.vias[board.classes[board.nets[v.net].net_class].via].diameter / 2;
        for (std::size_t l = 0; l < board.layers.size(); ++l)
            add(v.net, static_cast<int>(l), groups, true, {{v.at}, radius, false}, "via of " + board.nets[v.net].name);
        ++groups;
    }

    CheckReport report;
    const auto complain = [&](const Item& a, const std::string& other, double gap, double needed) {
        char text[64];
        std::snprintf(text, sizeof text, ": %.1f um, needs %.1f um", gap, needed);
        report.violations.push_back(a.name + " to " + other + " on " + board.layers[a.layer].name + text);
    };

    std::vector<int> parent(groups);
    std::iota(parent.begin(), parent.end(), 0);
    const std::function<int(int)> root = [&](int i) { return parent[i] == i ? i : parent[i] = root(parent[i]); };

    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.box.lo.x < b.box.lo.x; });
    double widest = 0;
    for (const NetClass& c : board.classes) widest = std::max(widest, c.clearance);
    for (std::size_t i = 0; i < items.size(); ++i) {
        const Item& a = items[i];
        for (std::size_t j = i + 1; j < items.size() && items[j].box.lo.x <= a.box.hi.x + widest; ++j) {
            const Item& b = items[j];
            if (a.layer != b.layer || a.group == b.group) continue;
            const double needed = std::max(a.clearance, b.clearance);
            if (!a.box.grown(needed).overlaps(b.box)) continue;
            if (a.net == b.net && a.net >= 0) {
                if (root(a.group) != root(b.group) && distance(a.shape, b.shape) == 0) parent[root(a.group)] = root(b.group);
            } else if (a.routed || b.routed) {
                const double gap = distance(a.shape, b.shape);
                if (gap < needed - kTolerance) complain(a, b.name, gap, needed);
            }
        }
        if (!a.routed) continue;
        for (const auto& k : board.keepouts) {
            if (k.layer != a.layer || !a.box.grown(a.clearance).overlaps(k.shape.bounds())) continue;
            const double gap = distance(a.shape, k.shape);
            if (gap < a.clearance - kTolerance) complain(a, "keepout", gap, a.clearance);
        }
        for (const auto& outline : board.outlines) {
            const double gap = distance(a.shape, Shape{outline, 0, false});
            if (gap < a.clearance - kTolerance || !inside(a.shape.points[0], board.outlines[0])) complain(a, "board edge", gap, a.clearance);
        }
    }

    for (const Plane& p : board.planes) {
        int first = -1;
        for (const Item& i : items) {
            if (i.net != p.net || i.layer != p.layer || !inside(i.shape.points[0], p.outline)) continue;
            if (first < 0) first = i.group;
            else parent[root(i.group)] = root(first);
        }
    }

    for (const Net& n : board.nets) {
        std::vector<int> roots;
        for (int p : n.pads) roots.push_back(root(p));
        std::sort(roots.begin(), roots.end());
        const auto pieces = std::unique(roots.begin(), roots.end()) - roots.begin();
        report.unconnected += std::max(0, static_cast<int>(pieces) - 1);
    }
    return report;
}

}  // namespace router
