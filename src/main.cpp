#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "router/router.hpp"

namespace {

constexpr const char* kUsage =
    "usage: dsnroute DESIGN.dsn [options]\n"
    "  -o FILE            session output, default DESIGN.ses\n"
    "  --svg FILE         draw the result\n"
    "  --frames PREFIX    draw every rip-up iteration as PREFIX00.svg, PREFIX01.svg, ...\n"
    "  --grid UM          lattice pitch, default picks 100 or 127 to fit the pads\n"
    "  --via-cost UM      track length worth one via, default 5000\n"
    "  --iterations N     rip-up limit, default 60\n";

void save(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
    if (!out.flush()) throw std::runtime_error("cannot write " + path);
}

}  // namespace

int main(int argc, char** argv) {
    try {
        std::string design, session, svg, frames;
        router::Options options;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            const auto next = [&]() -> std::string {
                if (++i >= argc) throw std::invalid_argument(arg + " needs a value");
                return argv[i];
            };
            if (arg == "-o") session = next();
            else if (arg == "--svg") svg = next();
            else if (arg == "--frames") frames = next();
            else if (arg == "--grid") options.pitch = std::stod(next());
            else if (arg == "--via-cost") options.via_cost = std::stod(next());
            else if (arg == "--iterations") options.max_iterations = std::stoi(next());
            else if (design.empty() && arg[0] != '-') design = arg;
            else throw std::invalid_argument("unexpected argument " + arg);
        }
        if (design.empty()) {
            std::fputs(kUsage, stderr);
            return 2;
        }
        if (session.empty()) session = design.substr(0, design.rfind(".dsn")) + ".ses";

        std::ifstream in(design, std::ios::binary);
        if (!in) throw std::runtime_error("cannot read " + design);
        std::stringstream text;
        text << in.rdbuf();
        const auto board = router::read_dsn(text.str());
        std::printf("%zu pads, %zu nets, %zu layers, %d connections\n", board.pads.size(), board.nets.size(), board.layers.size(),
                    board.connections());

        const auto start = std::chrono::steady_clock::now();
        const auto result = router::route(board, options, [&](const router::Progress& p, const router::Routing& r) {
            std::printf("iteration %2d: rerouted %3d nets, %3d in conflict\n", p.iteration, p.ripped, p.conflicted);
            if (frames.empty()) return;
            char name[16], caption[80];
            std::snprintf(name, sizeof name, "%02d.svg", p.iteration - 1);
            std::snprintf(caption, sizeof caption, "iteration %d: %d nets in conflict", p.iteration, p.conflicted);
            save(frames + name, write_svg(board, r, caption));
        });
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

        const auto report = check(board, result.routing);
        std::printf("routed %d of %d connections in %.2f s on a %g um grid\n%.1f mm of track, %zu vias, %zu clearance violations\n",
                    board.connections() - report.unconnected, board.connections(), seconds, result.pitch, result.routing.length() / 1000,
                    result.routing.vias.size(), report.violations.size());
        for (const auto& n : result.incomplete) std::printf("incomplete: %s\n", n.c_str());
        for (const auto& v : report.violations) std::fprintf(stderr, "violation: %s\n", v.c_str());
        save(session, write_ses(board, result.routing));
        if (!svg.empty()) save(svg, write_svg(board, result.routing));
        return report.unconnected || !report.violations.empty() ? 1 : 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 2;
    }
}
