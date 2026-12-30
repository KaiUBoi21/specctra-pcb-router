#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>

#include "router/board.hpp"

namespace router {

std::string write_ses(const Board& board, const Routing& routing) {
    constexpr double kPerMicrometre = 10;  // matches (resolution um 10)
    const auto units = [&](double v) { return std::llround(v * kPerMicrometre); };
    std::ostringstream out;
    out << "(session " << quoted(board.name) << "\n  (base_design " << quoted(board.name) << ")\n"
        << "  (routes\n    (resolution um 10)\n    (parser\n      (host_cad \"specctra-pcb-router\")\n      (host_version \"1.0\")\n    )\n"
        << "    (library_out\n";
    for (const ViaType& v : board.vias) {
        out << "      (padstack " << quoted(v.name) << '\n';
        for (const Layer& l : board.layers) out << "        (shape (circle " << quoted(l.name) << ' ' << units(v.diameter) << " 0 0))\n";
        out << "        (attach off)\n      )\n";
    }
    out << "    )\n    (network_out\n";
    for (std::size_t n = 0; n < board.nets.size(); ++n) {
        const int id = static_cast<int>(n);
        const NetClass& c = board.classes[board.nets[n].net_class];
        const bool used = std::any_of(routing.wires.begin(), routing.wires.end(), [&](const Wire& w) { return w.net == id; }) ||
                          std::any_of(routing.vias.begin(), routing.vias.end(), [&](const Via& v) { return v.net == id; });
        if (!used) continue;
        out << "      (net " << quoted(board.nets[n].name) << '\n';
        for (const Wire& w : routing.wires) {
            if (w.net != id) continue;
            out << "        (wire\n          (path " << quoted(board.layers[w.layer].name) << ' ' << units(c.width) << '\n';
            for (const Point& p : w.path) out << "            " << units(p.x) << ' ' << units(p.y) << '\n';
            out << "          )\n        )\n";
        }
        for (const Via& v : routing.vias)
            if (v.net == id) out << "        (via " << quoted(board.vias[c.via].name) << ' ' << units(v.at.x) << ' ' << units(v.at.y) << "\n        )\n";
        out << "      )\n";
    }
    out << "    )\n  )\n)\n";
    return out.str();
}

std::string write_svg(const Board& board, const Routing& routing, const std::string& caption) {
    static constexpr const char* kInner[]{"#4fb286", "#c792ea", "#e8d36b", "#5cc8d7"};
    const int count = static_cast<int>(board.layers.size());
    const auto color = [&](int layer) -> std::string {
        return layer == 0 ? "#d9594c" : layer == count - 1 ? "#4a7fd0" : kInner[(layer - 1) % 4];
    };
    Shape outline{board.outlines[0], 0, true};
    const Box box = outline.bounds().grown(1500);
    const double caption_height = caption.empty() ? 0 : 5000;

    std::ostringstream out;
    out.precision(8);
    const auto draw = [&](const Shape& s, const std::string& fill) {
        if (s.points.size() == 1) {
            out << "<circle cx=\"" << s.points[0].x << "\" cy=\"" << s.points[0].y << "\" r=\"" << s.radius << "\" fill=\"" << fill << "\"/>\n";
            return;
        }
        out << "<path d=\"";
        for (std::size_t i = 0; i < s.points.size(); ++i) out << (i ? 'L' : 'M') << s.points[i].x << ' ' << s.points[i].y;
        out << (s.filled ? "Z" : "") << "\" fill=\"" << (s.filled ? fill : "none") << "\" stroke=\"" << fill << "\" stroke-width=\"" << 2 * s.radius << "\"/>\n";
    };

    out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " << box.hi.x - box.lo.x << ' ' << box.hi.y - box.lo.y + caption_height
        << "\" stroke-linecap=\"round\" stroke-linejoin=\"round\">\n<rect width=\"100%\" height=\"100%\" fill=\"#0f1419\"/>\n"
        << "<g transform=\"matrix(1 0 0 -1 " << -box.lo.x << ' ' << box.hi.y << ")\">\n";
    for (const auto& o : board.outlines) {
        out << "<path d=\"";
        for (std::size_t i = 0; i < o.size(); ++i) out << (i ? 'L' : 'M') << o[i].x << ' ' << o[i].y;
        out << "Z\" fill=\"#16202a\" stroke=\"#8494a3\" stroke-width=\"150\"/>\n";
    }
    for (int l = count - 1; l >= 0; --l) {
        out << "<g opacity=\"0.85\">\n";
        for (const Wire& w : routing.wires)
            if (w.layer == l) draw({w.path, board.classes[board.nets[w.net].net_class].width / 2, false}, color(l));
        for (const Pad& p : board.pads)
            if (p.copper.size() == 1 && p.copper[0].layer == l) draw(p.copper[0].shape, color(l));
        out << "</g>\n";
    }
    for (const Pad& p : board.pads)
        if (p.copper.size() > 1) draw(p.copper[0].shape, "#c9a24b");
    for (const Via& v : routing.vias) {
        const double r = board.vias[board.classes[board.nets[v.net].net_class].via].diameter / 2;
        draw({{v.at}, r, false}, "#dfe5ea");
        draw({{v.at}, r / 2, false}, "#0f1419");
    }
    out << "</g>\n";
    if (!caption.empty())
        out << "<text x=\"1500\" y=\"" << box.hi.y - box.lo.y + 3000 << "\" fill=\"#d5dce3\" font-family=\"Menlo, Consolas, monospace\" font-size=\"2600\">"
            << caption << "</text>\n";
    out << "</svg>\n";
    return out.str();
}

}  // namespace router
