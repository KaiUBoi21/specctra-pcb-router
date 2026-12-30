#include "router/router.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <queue>

namespace router {

namespace {

constexpr double kSqrt2 = 1.41421356237309504880;
constexpr int kFree = -1, kBlocked = -2;

struct Lattice {
    Point origin;
    double pitch;
};

Point center_of(const Shape& s) {
    const Box b = s.bounds();
    return (b.lo + b.hi) * 0.5;
}

// A lattice that passes through the pads can use gaps that are only just wide
// enough, such as one track between two DIP pins.
Lattice choose_lattice(const Board& board, double pitch) {
    std::vector<double> candidates{pitch};
    if (pitch <= 0) candidates = {127, 100};
    Lattice best{{}, candidates[0]};
    int best_hits = -1;
    for (double p : candidates) {
        const auto phase = [&](double Point::*axis) {
            std::map<long, int> count;
            for (const Pad& pad : board.pads) ++count[std::lround(std::fmod(std::fmod(center_of(pad.copper[0].shape).*axis, p) + p, p))];
            const auto top = std::max_element(count.begin(), count.end(), [](auto& a, auto& b) { return a.second < b.second; });
            return top == count.end() ? std::pair{0L, 0} : std::pair{top->first, top->second};
        };
        const auto [x, nx] = phase(&Point::x);
        const auto [y, ny] = phase(&Point::y);
        if (nx + ny > best_hits) {
            best_hits = nx + ny;
            best = {{static_cast<double>(x), static_cast<double>(y)}, p};
        }
    }
    return best;
}

class Router {
public:
    Router(const Board& board, const Options& options) : board_(board), options_(options) {
        const Lattice lattice = choose_lattice(board, options.pitch);
        pitch_ = lattice.pitch;
        const Box box = Shape{board.outlines[0], 0, true}.bounds();
        origin_ = {lattice.origin.x + std::floor((box.lo.x - lattice.origin.x) / pitch_) * pitch_,
                   lattice.origin.y + std::floor((box.lo.y - lattice.origin.y) / pitch_) * pitch_};
        nx_ = static_cast<int>((box.hi.x - origin_.x) / pitch_) + 2;
        ny_ = static_cast<int>((box.hi.y - origin_.y) / pitch_) + 2;
        area_ = nx_ * ny_;
        layers_ = static_cast<int>(board.layers.size());
        const std::size_t nodes = std::size_t(area_) * layers_;
        for (std::size_t k = 0; k < board.classes.size(); ++k) {
            track_owner_.emplace_back(nodes, kFree);
            via_owner_.emplace_back(area_, kFree);
            track_use_.emplace_back(nodes, 0);
            via_use_.emplace_back(area_, 0);
        }
        history_.assign(nodes, 0);
        cost_.assign(nodes, 0);
        from_.assign(nodes, 0);
        visited_.assign(nodes, 0);
        marked_.assign(nodes, 0);
        goal_.assign(nodes, 0);
        routes_.resize(board.nets.size());
        block_fixed_copper();
        find_terminals();
    }

    RouteResult run(const std::function<void(const Progress&, const Routing&)>& report) {
        std::vector<int> order;
        for (std::size_t n = 0; n < board_.nets.size(); ++n)
            if (board_.nets[n].pads.size() > 1) order.push_back(static_cast<int>(n));
        std::sort(order.begin(), order.end(), [&](int a, int b) { return span(a) < span(b); });

        RouteResult result;
        std::vector<int> pending = order;
        double pressure = 0.5;
        std::size_t fewest = order.size() + 1;
        int stalled = 0;
        while (!pending.empty() && result.iterations < options_.max_iterations && stalled < options_.patience) {
            ++result.iterations;
            for (int n : pending) {
                remove(n);
                routes_[n] = search(n, pressure, false);
                insert(n);
            }
            Progress progress{result.iterations, static_cast<int>(pending.size()), 0};
            pending.clear();
            for (int n : order)
                if (conflicts(n, true) > 0) pending.push_back(n);
            progress.conflicted = static_cast<int>(pending.size());
            if (report) report(progress, routing());
            pressure = std::min(pressure * 1.6, 1e4);
            stalled = pending.size() < fewest ? 0 : stalled + 1;
            fewest = std::min(fewest, pending.size());
        }
        make_legal(order);
        for (int pass = 0; pass < options_.cleanup_passes; ++pass) tidy(order);

        result.routing = routing();
        result.pitch = pitch_;
        for (int n : order)
            if (routes_[n].missing) result.incomplete.push_back(board_.nets[n].name);
        return result;
    }

private:
    struct Path {
        std::vector<int> nodes;  // consecutive nodes differ by one step or one layer change
    };
    struct Route {
        std::vector<Path> paths;
        std::vector<int> vias;  // cells
        int missing = 0;
        double cost = 0;
        // Nodes and cells this route denies to each class, one entry each.
        std::vector<std::vector<int>> track_shadow, via_shadow;
    };

    int cell_of(int node) const { return node % area_; }
    int layer_of(int node) const { return node / area_; }
    Point at(int cell) const { return {origin_.x + (cell % nx_) * pitch_, origin_.y + (cell / nx_) * pitch_}; }
    const NetClass& class_of(int net) const { return board_.classes[board_.nets[net].net_class]; }
    double via_radius(const NetClass& c) const { return board_.vias[c.via].diameter / 2; }

    double span(int net) const {
        Box b{{1e18, 1e18}, {-1e18, -1e18}};
        for (int p : board_.nets[net].pads) {
            const Point c = center_of(board_.pads[p].copper[0].shape);
            b.lo = {std::min(b.lo.x, c.x), std::min(b.lo.y, c.y)};
            b.hi = {std::max(b.hi.x, c.x), std::max(b.hi.y, c.y)};
        }
        return b.hi.x - b.lo.x + b.hi.y - b.lo.y;
    }

    // Calls f(cell) for lattice points closer to the shape than the limit.
    template <class F>
    void near(const Shape& s, double limit, F&& f) const {
        if (!s.filled && s.points.size() > 2) {  // one box per segment instead of one around the whole path
            for (std::size_t i = 1; i < s.points.size(); ++i) near({{s.points[i - 1], s.points[i]}, s.radius, false}, limit, f);
            return;
        }
        const Box b = s.bounds().grown(limit);
        const int x0 = std::max(0, static_cast<int>(std::ceil((b.lo.x - origin_.x) / pitch_)));
        const int y0 = std::max(0, static_cast<int>(std::ceil((b.lo.y - origin_.y) / pitch_)));
        const int x1 = std::min(nx_ - 1, static_cast<int>(std::floor((b.hi.x - origin_.x) / pitch_)));
        const int y1 = std::min(ny_ - 1, static_cast<int>(std::floor((b.hi.y - origin_.y) / pitch_)));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const int cell = y * nx_ + x;
                if (distance(at(cell), s) < limit) f(cell);
            }
    }

    // If both ends of a step are at least this far from an obstacle, every point
    // between them is at least `gap` away, because no point of the step is more
    // than half a diagonal from an end. The epsilon absorbs rounding.
    double step_limit(double gap) const { return std::sqrt(gap * gap + pitch_ * pitch_ / 2) - 1e-6; }

    static void claim(int& owner, int net) {
        if (owner == kFree) owner = net;
        else if (owner != net) owner = kBlocked;
    }

    void block_fixed_copper() {
        for (std::size_t k = 0; k < board_.classes.size(); ++k) {
            const NetClass& c = board_.classes[k];
            const double half = c.width / 2, radius = via_radius(c);
            auto& tracks = track_owner_[k];
            auto& vias = via_owner_[k];
            for (const Pad& pad : board_.pads) {
                const double clearance = std::max(c.clearance, board_.classes[pad.net < 0 ? 0 : board_.nets[pad.net].net_class].clearance);
                const int owner = pad.net < 0 ? kBlocked : pad.net;
                for (const auto& s : pad.copper) {
                    near(s.shape, step_limit(half + clearance), [&](int cell) { claim(tracks[s.layer * area_ + cell], owner); });
                    // Also blocks the pad's own net: no via in pad, no overlapping drills.
                    near(s.shape, radius + clearance, [&](int cell) { vias[cell] = kBlocked; });
                }
            }
            for (const auto& s : board_.keepouts) {
                near(s.shape, step_limit(half + c.clearance), [&](int cell) { tracks[s.layer * area_ + cell] = kBlocked; });
                near(s.shape, radius + c.clearance, [&](int cell) { vias[cell] = kBlocked; });
            }
            for (const auto& outline : board_.outlines) {
                std::vector<Point> loop = outline;
                loop.push_back(outline.front());
                const Shape edge{loop, 0, false};
                near(edge, step_limit(half + c.clearance), [&](int cell) {
                    for (int l = 0; l < layers_; ++l) tracks[l * area_ + cell] = kBlocked;
                });
                near(edge, radius + c.clearance, [&](int cell) { vias[cell] = kBlocked; });
            }
            for (int cell = 0; cell < area_; ++cell) {
                const bool on_board = inside(at(cell), board_.outlines[0]);
                if (!on_board) vias[cell] = kBlocked;
                for (int l = 0; l < layers_; ++l)
                    if (!on_board || !board_.layers[l].routable) tracks[l * area_ + cell] = kBlocked;
            }
        }
    }

    // Each pad connects at the legal lattice point nearest its center. For a
    // wide track next to a close neighbor that is off to one side.
    void find_terminals() {
        terminals_.resize(board_.pads.size());
        for (std::size_t p = 0; p < board_.pads.size(); ++p) {
            const Pad& pad = board_.pads[p];
            if (pad.net < 0) continue;
            for (const auto& s : pad.copper) {
                const Point c = center_of(s.shape);
                const auto& owner = track_owner_[board_.nets[pad.net].net_class];
                int best = -1;
                double closest = std::numeric_limits<double>::infinity();
                near(s.shape, 1e-3, [&](int cell) {
                    const double d = std::hypot(at(cell).x - c.x, at(cell).y - c.y);
                    if (owner[s.layer * area_ + cell] == pad.net && d < closest) closest = d, best = s.layer * area_ + cell;
                });
                if (best >= 0) terminals_[p].push_back(best);
            }
        }
    }

    double octile(int a, int b) const {
        const int dx = std::abs(a % nx_ - b % nx_), dy = std::abs(a / nx_ - b / nx_);
        return pitch_ * (std::max(dx, dy) + (kSqrt2 - 1) * std::min(dx, dy));
    }

    int plane_at(int net, Point p) const {
        for (const Plane& plane : board_.planes)
            if (plane.net == net && inside(p, plane.outline)) return plane.layer;
        return -1;
    }

    // Grows a tree from the first pad to the closest unreached pad until all are
    // joined. With `strict`, other nets are obstacles instead of extra cost.
    Route search(int net, double pressure, bool strict) {
        Route route;
        std::vector<int> todo = board_.nets[net].pads, tree;
        if (std::any_of(board_.planes.begin(), board_.planes.end(), [&](const Plane& p) { return p.net == net; }))
            return search_plane(net, pressure, strict);
        const auto start = std::find_if(todo.begin(), todo.end(), [&](int p) { return !terminals_[p].empty(); });
        if (start == todo.end()) {
            route.missing = static_cast<int>(todo.size()) - 1;
            return route;
        }
        tree = terminals_[*start];
        todo.erase(start);
        while (!todo.empty()) {
            std::size_t pick = 0;
            double closest = std::numeric_limits<double>::infinity();
            for (std::size_t i = 0; i < todo.size(); ++i)
                for (int t : terminals_[todo[i]])
                    for (int n : tree)
                        if (const double d = octile(cell_of(t), cell_of(n)); d < closest) closest = d, pick = i;
            const int pad = todo[pick];
            todo.erase(todo.begin() + static_cast<long>(pick));
            Path path;
            if (terminals_[pad].empty() || !connect(net, tree, terminals_[pad], false, route, pressure, strict, path)) {
                ++route.missing;
                continue;
            }
            tree.insert(tree.end(), terminals_[pad].begin(), terminals_[pad].end());
            adopt(std::move(path), route, tree);
        }
        return route;
    }

    static bool contains(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

    void adopt(Path path, Route& route, std::vector<int>& tree) const {
        for (std::size_t i = 1; i < path.nodes.size(); ++i)
            if (cell_of(path.nodes[i]) == cell_of(path.nodes[i - 1]) && !contains(route.vias, cell_of(path.nodes[i])))
                route.vias.push_back(cell_of(path.nodes[i]));
        tree.insert(tree.end(), path.nodes.begin(), path.nodes.end());
        route.paths.push_back(std::move(path));
    }

    // Through-hole pads already touch the plane. Every other pad needs a path to
    // copper that does, or a via into the plane.
    Route search_plane(int net, double pressure, bool strict) {
        Route route;
        std::vector<int> todo, tree;
        for (int p : board_.nets[net].pads) {
            const bool joined = std::any_of(board_.pads[p].copper.begin(), board_.pads[p].copper.end(), [&](const LayerShape& s) {
                return plane_at(net, s.shape.points[0]) == s.layer;
            });
            if (joined) tree.insert(tree.end(), terminals_[p].begin(), terminals_[p].end());
            else todo.push_back(p);
        }
        for (int p : todo) {
            Path path;
            if (terminals_[p].empty() || !connect(net, terminals_[p], tree, true, route, pressure, strict, path)) ++route.missing;
            else adopt(std::move(path), route, tree);
        }
        return route;
    }

    // With `to_plane` there is no single destination, so the bound on remaining
    // cost is zero and the search degrades to Dijkstra's.
    bool connect(int net, const std::vector<int>& tree, const std::vector<int>& targets, bool to_plane, Route& route, double pressure, bool strict, Path& out) {
        const int k = board_.nets[net].net_class;
        const auto &tracks = track_owner_[k], &vias = via_owner_[k];
        const auto &track_use = track_use_[k], &via_use = via_use_[k];
        const int goal = to_plane ? -1 : cell_of(targets[0]);
        const auto remaining = [&](int cell) { return to_plane ? 0.0 : octile(cell, goal); };
        const double drill_gap = 2 * via_radius(class_of(net)) + class_of(net).clearance;
        ++epoch_;
        for (int t : targets) goal_[t] = epoch_;

        using Entry = std::pair<float, int>;
        std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
        const auto relax = [&](int node, int parent, double g) {
            const auto cost = static_cast<float>(g);
            if (visited_[node] == epoch_ && cost_[node] <= cost) return;
            visited_[node] = epoch_;
            cost_[node] = cost;
            from_[node] = parent;
            open.push({static_cast<float>(g + remaining(cell_of(node))), node});
        };
        for (int n : tree) relax(n, n, 0);

        static constexpr int kDx[]{1, 1, 0, -1, -1, -1, 0, 1}, kDy[]{0, 1, 1, 1, 0, -1, -1, -1};
        while (!open.empty()) {
            const auto [f, node] = open.top();
            open.pop();
            const double g = cost_[node];
            const int cell = cell_of(node), layer = layer_of(node), x = cell % nx_, y = cell / nx_;
            if (f > g + remaining(cell) + 0.5) continue;  // stale entry
            if (goal_[node] == epoch_) {
                int n = node;
                while (from_[n] != n) out.nodes.push_back(n), n = from_[n];
                out.nodes.push_back(n);
                std::reverse(out.nodes.begin(), out.nodes.end());
                route.cost += g;
                return true;
            }
            const int parent = from_[node];
            const int heading_x = x - cell_of(parent) % nx_, heading_y = y - cell_of(parent) / nx_;
            for (int d = 0; d < 8; ++d) {
                const int tx = x + kDx[d], ty = y + kDy[d];
                if (tx < 0 || ty < 0 || tx >= nx_ || ty >= ny_) continue;
                const int next = layer * area_ + ty * nx_ + tx;
                if (tracks[next] != kFree && tracks[next] != net) continue;
                if (strict && track_use[next]) continue;
                const bool diagonal = kDx[d] && kDy[d];
                // Alternating preferred directions keeps layers from blocking each other.
                const bool against = layers_ > 1 && !diagonal && (layer % 2 == 0 ? kDx[d] == 0 : kDy[d] == 0);
                double step = pitch_ * (diagonal ? kSqrt2 : 1) * (against ? 1.4 : 1);
                step *= 1 + history_[next] + pressure * track_use[next];
                if ((heading_x || heading_y) && (heading_x != kDx[d] || heading_y != kDy[d])) step += 0.5 * pitch_;
                relax(next, node, g + step);
            }
            if (vias[cell] != kFree || (strict && via_use[cell]) || layers_ == 1) continue;
            const Point here = at(cell);
            if (std::any_of(route.vias.begin(), route.vias.end(), [&](int v) {
                    return v != cell && std::hypot(at(v).x - here.x, at(v).y - here.y) < drill_gap;
                }))
                continue;
            const double step = options_.via_cost * (1 + history_[cell] + pressure * via_use[cell]);
            const int plane = to_plane ? plane_at(net, here) : -1;
            for (int l = 0; l < layers_; ++l) {
                if (l == plane) goal_[l * area_ + cell] = epoch_;
                if (l != layer && (board_.layers[l].routable || l == plane)) relax(l * area_ + cell, node, g + step);
            }
        }
        return false;
    }

    std::vector<Wire> wires_of(int net) const {
        std::vector<Wire> out;
        for (const Path& path : routes_[net].paths) {
            Wire wire{net, layer_of(path.nodes[0]), {at(cell_of(path.nodes[0]))}};
            const auto flush = [&](int next) {
                if (wire.path.size() > 1) out.push_back(wire);
                wire = {net, layer_of(next), {at(cell_of(next))}};
            };
            int previous_step = 0;
            for (std::size_t i = 1; i < path.nodes.size(); ++i) {
                const int a = path.nodes[i - 1], b = path.nodes[i];
                if (layer_of(a) != layer_of(b)) {
                    flush(b);
                    previous_step = 0;
                    continue;
                }
                if (b - a == previous_step) wire.path.back() = at(cell_of(b));
                else wire.path.push_back(at(cell_of(b)));
                previous_step = b - a;
            }
            flush(path.nodes.back());
        }
        return out;
    }

    // Computes which nodes the route takes from every class and counts them.
    void insert(int net) {
        Route& r = routes_[net];
        const NetClass& own = class_of(net);
        const auto wires = wires_of(net);
        r.track_shadow.assign(board_.classes.size(), {});
        r.via_shadow.assign(board_.classes.size(), {});
        for (std::size_t k = 0; k < board_.classes.size(); ++k) {
            const NetClass& c = board_.classes[k];
            const double clearance = std::max(c.clearance, own.clearance);
            ++mark_;
            const auto shade_track = [&](int node) {
                if (marked_[node] == mark_) return;
                marked_[node] = mark_;
                r.track_shadow[k].push_back(node);
            };
            for (const Wire& w : wires)
                near({w.path, own.width / 2, false}, step_limit(c.width / 2 + clearance), [&](int cell) { shade_track(w.layer * area_ + cell); });
            for (int v : r.vias)
                near({{at(v)}, via_radius(own), false}, step_limit(c.width / 2 + clearance), [&](int cell) {
                    for (int l = 0; l < layers_; ++l) shade_track(l * area_ + cell);
                });
            ++mark_;
            const auto shade_via = [&](int cell) {
                if (marked_[cell] == mark_) return;
                marked_[cell] = mark_;
                r.via_shadow[k].push_back(cell);
            };
            for (const Wire& w : wires) near({w.path, own.width / 2, false}, step_limit(via_radius(c) + clearance), shade_via);
            for (int v : r.vias) near({{at(v)}, via_radius(own), false}, via_radius(c) + clearance, shade_via);
            for (int node : r.track_shadow[k]) ++track_use_[k][node];
            for (int cell : r.via_shadow[k]) ++via_use_[k][cell];
        }
    }

    void remove(int net) {
        Route& r = routes_[net];
        for (std::size_t k = 0; k < r.track_shadow.size(); ++k) {
            for (int node : r.track_shadow[k]) --track_use_[k][node];
            for (int cell : r.via_shadow[k]) --via_use_[k][cell];
        }
        r = {};
    }

    // Counts nodes of the route that lie in the shadow of another net.
    int conflicts(int net, bool remember) {
        const Route& r = routes_[net];
        if (r.paths.empty()) return 0;
        const int k = board_.nets[net].net_class;
        ++mark_;
        for (int node : r.track_shadow[k]) marked_[node] = mark_;
        int count = 0;
        for (const Path& p : r.paths)
            for (int node : p.nodes)
                if (track_use_[k][node] > (marked_[node] == mark_)) {
                    ++count;
                    if (remember) history_[node] += 5.0f;
                }
        ++mark_;
        for (int cell : r.via_shadow[k]) marked_[cell] = mark_;
        for (int cell : r.vias)
            if (via_use_[k][cell] > (marked_[cell] == mark_)) {
                ++count;
                if (remember) history_[cell] += 5.0f;
            }
        return count;
    }

    // Drops the worst offenders until nothing overlaps, then offers them
    // whatever room is left.
    void make_legal(const std::vector<int>& order) {
        std::vector<int> dropped;
        for (;;) {
            int worst = -1, most = 0;
            for (int n : order)
                if (const int c = conflicts(n, false); c > most) most = c, worst = n;
            if (worst < 0) break;
            remove(worst);
            dropped.push_back(worst);
        }
        std::sort(dropped.begin(), dropped.end(), [&](int a, int b) { return span(a) < span(b); });
        for (int n : dropped) {
            routes_[n] = search(n, 0, true);
            insert(n);
        }
    }

    // Reroutes nets one at a time around the finished others. Detours forced by
    // congestion that has since moved away disappear here.
    void tidy(const std::vector<int>& order) {
        std::fill(history_.begin(), history_.end(), 0.0f);
        for (int n : order) {
            Route old = routes_[n];
            remove(n);
            Route fresh = search(n, 0, true);
            routes_[n] = fresh.missing <= old.missing ? std::move(fresh) : std::move(old);
            insert(n);
        }
    }

    Routing routing() const {
        Routing out;
        for (std::size_t n = 0; n < routes_.size(); ++n) {
            for (Wire& w : wires_of(static_cast<int>(n))) out.wires.push_back(std::move(w));
            for (int v : routes_[n].vias) out.vias.push_back({static_cast<int>(n), at(v)});
        }
        return out;
    }

    const Board& board_;
    Options options_;
    double pitch_;
    Point origin_;
    int nx_, ny_, area_, layers_;
    // Per class: which net may enter a node, and how many routes shade it.
    std::vector<std::vector<int>> track_owner_, via_owner_;
    std::vector<std::vector<std::uint16_t>> track_use_, via_use_;
    std::vector<std::vector<int>> terminals_;
    std::vector<float> history_, cost_;
    std::vector<int> from_, visited_, marked_, goal_;
    int epoch_ = 0, mark_ = 0;
    std::vector<Route> routes_;
};

}  // namespace

RouteResult route(const Board& board, const Options& options, const std::function<void(const Progress&, const Routing&)>& report) {
    return Router(board, options).run(report);
}

}  // namespace router
