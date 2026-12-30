#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

#include "router/board.hpp"

namespace router {

namespace {

constexpr double kPi = 3.14159265358979323846;

double micrometres_per(const std::string& unit) {
    if (unit == "um") return 1;
    if (unit == "mm") return 1000;
    if (unit == "cm") return 10000;
    if (unit == "mil") return 25.4;
    if (unit == "inch") return 25400;
    throw ParseError("unknown unit '" + unit + "'");
}

struct Transform {
    Point shift;
    double angle = 0;  // degrees, counterclockwise
    bool mirror = false;

    Point operator()(Point p) const {
        if (mirror) p.x = -p.x;
        const double a = angle * kPi / 180;
        // Exact at right angles, so pads stay on their lattice.
        const double c = std::fmod(angle, 90) == 0 ? std::round(std::cos(a)) : std::cos(a);
        const double s = std::fmod(angle, 90) == 0 ? std::round(std::sin(a)) : std::sin(a);
        return Point{p.x * c - p.y * s, p.x * s + p.y * c} + shift;
    }
    Shape operator()(Shape s) const {
        for (Point& p : s.points) p = (*this)(p);
        return s;
    }
};

class Reader {
public:
    explicit Reader(const Node& pcb) : pcb_(pcb) {
        if (pcb.head() != "pcb") throw ParseError("not a Specctra design file");
        if (const Node* u = pcb.find("unit")) scale_ = micrometres_per(u->at(1));
        else scale_ = micrometres_per(pcb.get("resolution").at(1));
    }

    Board read() {
        if (pcb_.children.size() > 1 && !pcb_.children[1].list) board_.name = pcb_.children[1].text;
        structure(pcb_.get("structure"));
        library(pcb_.get("library"));
        placement(pcb_.get("placement"));
        network(pcb_.get("network"));
        return std::move(board_);
    }

private:
    using LayerRef = int;
    static constexpr LayerRef kAllLayers = -1;

    LayerRef layer(const std::string& name, const Node& at) const {
        for (std::size_t i = 0; i < board_.layers.size(); ++i)
            if (board_.layers[i].name == name) return static_cast<int>(i);
        if (name == "signal" || name == "pcb") return kAllLayers;
        throw ParseError("line " + std::to_string(at.line) + ": unknown layer '" + name + "'");
    }

    std::vector<Point> points(const Node& n, std::size_t from) const {
        std::vector<Point> out;
        for (std::size_t i = from; i + 1 < n.children.size() && !n.children[i].list; i += 2)
            out.push_back({n.number(i) * scale_, n.number(i + 1) * scale_});
        if (out.empty()) throw ParseError("line " + std::to_string(n.line) + ": shape has no points");
        return out;
    }

    // Returns the layer reference and shape of circle, rect, polygon, or path.
    std::pair<LayerRef, Shape> shape(const Node& n) const {
        const LayerRef on = layer(n.at(1), n);
        const auto kind = n.head();
        if (kind == "circle") {
            const Point center = n.children.size() > 4 ? Point{n.number(3) * scale_, n.number(4) * scale_} : Point{};
            return {on, {{center}, n.number(2) * scale_ / 2, false}};
        }
        if (kind == "rect") {
            const auto c = points(n, 2);
            if (c.size() != 2) throw ParseError("line " + std::to_string(n.line) + ": rect needs two corners");
            return {on, {{c[0], {c[1].x, c[0].y}, c[1], {c[0].x, c[1].y}}, 0, true}};
        }
        if (kind == "polygon") return {on, {points(n, 3), n.number(2) * scale_ / 2, true}};
        if (kind == "path") return {on, {points(n, 3), n.number(2) * scale_ / 2, false}};
        throw ParseError("line " + std::to_string(n.line) + ": unsupported shape '" + std::string(kind) + "'");
    }

    void add_shape(std::vector<LayerShape>& out, LayerRef on, const Shape& s, bool flip) const {
        const int count = static_cast<int>(board_.layers.size());
        for (int l = 0; l < count; ++l)
            if (on == kAllLayers || on == l) out.push_back({flip ? count - 1 - l : l, s});
    }

    static bool is_keepout(const Node& n) { return n.head() == "keepout" || n.head() == "wire_keepout"; }

    void structure(const Node& s) {
        for (const Node& n : s.children)
            if (n.head() == "layer") {
                const Node* type = n.find("type");
                board_.layers.push_back({n.at(1), !type || type->at(1) == "signal"});
            }
        if (board_.layers.empty()) throw ParseError("design has no layers");
        for (const Node& n : s.children) {
            if (n.head() == "boundary") {
                for (const Node& c : n.children)
                    if (c.list) board_.outlines.push_back(shape(c).second.points);
            } else if (is_keepout(n)) {
                keepout(n, {}, false);
            } else if (n.head() == "via") {
                for (std::size_t i = 1; i < n.children.size() && !n.children[i].list; ++i) board_.vias.push_back({n.at(i), 0});
            }
        }
        if (board_.outlines.empty()) throw ParseError("design has no boundary");
        if (board_.vias.empty()) throw ParseError("design has no via");
        board_.classes.push_back({"default", 0, 0, 0});
        if (const Node* r = s.find("rule")) rule(*r, board_.classes[0]);
    }

    void rule(const Node& n, NetClass& c) const {
        for (const Node& r : n.children) {
            if (r.head() == "width") c.width = r.number(1) * scale_;
            // Typed clearances such as smd_smd only relax pad-to-pad spacing.
            if (r.head() == "clearance" && r.children.size() == 2) c.clearance = r.number(1) * scale_;
        }
    }

    void keepout(const Node& n, const Transform& t, bool flip) {
        for (const Node& c : n.children)
            if (c.list && (c.head() == "circle" || c.head() == "rect" || c.head() == "polygon" || c.head() == "path")) {
                const auto [on, s] = shape(c);
                add_shape(board_.keepouts, on, t(s), flip);
            }
    }

    void library(const Node& lib) {
        for (const Node& n : lib.children) {
            if (n.head() == "image") images_[n.at(1)] = &n;
            if (n.head() != "padstack") continue;
            auto& stack = padstacks_[n.at(1)];
            for (const Node& c : n.children)
                if (c.head() == "shape" && c.children.size() > 1) stack.push_back(shape(c.children[1]));
        }
        for (ViaType& v : board_.vias) {
            const auto it = padstacks_.find(v.name);
            if (it == padstacks_.end() || it->second.empty()) throw ParseError("via '" + v.name + "' has no padstack");
            v.diameter = 2 * it->second[0].second.radius;
        }
    }

    void placement(const Node& p) {
        for (const Node& component : p.children) {
            if (component.head() != "component") continue;
            const auto image = images_.find(component.at(1));
            if (image == images_.end()) throw ParseError("no image '" + component.at(1) + "'");
            for (const Node& place : component.children) {
                if (place.head() != "place" || place.children.size() < 6) continue;
                const bool back = place.at(4) == "back";
                const Transform t{{place.number(2) * scale_, place.number(3) * scale_}, place.number(5), back};
                instantiate(*image->second, place.at(1), t, back);
            }
        }
    }

    void instantiate(const Node& image, const std::string& reference, const Transform& t, bool back) {
        for (const Node& n : image.children) {
            if (is_keepout(n)) keepout(n, t, back);
            if (n.head() != "pin") continue;
            const Node* rotate = n.find("rotate");
            const std::size_t at = rotate ? 3 : 2;
            const Transform local{{n.number(at + 1) * scale_, n.number(at + 2) * scale_}, rotate ? rotate->number(1) : 0, false};
            const auto stack = padstacks_.find(n.at(1));
            if (stack == padstacks_.end()) throw ParseError("no padstack '" + n.at(1) + "'");
            Pad pad;
            pad.name = reference + "-" + n.at(at);
            for (const auto& [on, s] : stack->second) add_shape(pad.copper, on, t(local(s)), back);
            pad_index_[pad.name] = static_cast<int>(board_.pads.size());
            board_.pads.push_back(std::move(pad));
        }
    }

    void network(const Node& network) {
        std::map<std::string, int> net_index;
        for (const Node& n : network.children) {
            if (n.head() != "net") continue;
            Net net{n.at(1), 0, {}};
            const int id = static_cast<int>(board_.nets.size());
            if (const Node* pins = n.find("pins"))
                for (std::size_t i = 1; i < pins->children.size(); ++i) {
                    const auto it = pad_index_.find(pins->at(i));
                    if (it == pad_index_.end()) throw ParseError("net '" + net.name + "' has unknown pin '" + pins->at(i) + "'");
                    board_.pads[it->second].net = id;
                    net.pads.push_back(it->second);
                }
            net_index[net.name] = id;
            board_.nets.push_back(std::move(net));
        }
        // Pours on signal layers are refilled around the tracks by the CAD tool,
        // so only power layers count as connections here.
        for (const Node& n : pcb_.get("structure").children) {
            if (n.head() != "plane") continue;
            const auto it = net_index.find(n.at(1));
            for (const Node& c : n.children) {
                if (it == net_index.end() || c.head() != "polygon") continue;
                const auto [on, s] = shape(c);
                if (on != kAllLayers && !board_.layers[on].routable) board_.planes.push_back({it->second, on, s.points});
            }
        }
        // Without a pour there is nothing on a power layer to protect.
        for (std::size_t l = 0; l < board_.layers.size(); ++l)
            if (std::none_of(board_.planes.begin(), board_.planes.end(), [&](const Plane& p) { return p.layer == static_cast<int>(l); }))
                board_.layers[l].routable = true;
        for (const Node& n : network.children) {
            if (n.head() != "class") continue;
            NetClass c = board_.classes[0];
            c.name = n.at(1);
            if (const Node* r = n.find("rule")) rule(*r, c);
            if (const Node* circuit = n.find("circuit"))
                if (const Node* use = circuit->find("use_via"))
                    for (std::size_t i = 0; i < board_.vias.size(); ++i)
                        if (board_.vias[i].name == use->at(1)) c.via = static_cast<int>(i);
            for (std::size_t i = 2; i < n.children.size() && !n.children[i].list; ++i) {
                const auto it = net_index.find(n.at(i));
                if (it != net_index.end()) board_.nets[it->second].net_class = static_cast<int>(board_.classes.size());
            }
            board_.classes.push_back(c);
        }
        for (const NetClass& c : board_.classes)
            if (c.width <= 0 || c.clearance < 0) throw ParseError("class '" + c.name + "' has no track width");
    }

    const Node& pcb_;
    double scale_ = 1;
    Board board_;
    std::map<std::string, const Node*> images_;
    std::map<std::string, std::vector<std::pair<LayerRef, Shape>>> padstacks_;
    std::map<std::string, int> pad_index_;
};

}  // namespace

Board read_dsn(std::string_view text) {
    const Node pcb = parse_sexpr(text);
    return Reader(pcb).read();
}

int Board::connections() const {
    int total = 0;
    for (const Net& n : nets) total += n.pads.empty() ? 0 : static_cast<int>(n.pads.size()) - 1;
    return total;
}

}  // namespace router
