#pragma once

#include <sstream>
#include <string>
#include <vector>

#include "router/board.hpp"

// Builds small DSN files: a square board whose pads are one-pin components.
struct Design {
    struct Pin {
        double x, y;
        std::string net;
        bool through = false;
        bool back = false;
    };
    double size = 10000;
    std::vector<std::string> layers{"signal", "signal"};
    std::vector<Pin> pins;
    std::string structure;  // extra keepouts or planes

    std::string text() const {
        std::ostringstream out;
        out << "(pcb test (parser (string_quote \") (space_in_quoted_tokens on)) (resolution um 10) (unit um)\n(structure\n";
        for (std::size_t i = 0; i < layers.size(); ++i) out << "(layer L" << i << " (type " << layers[i] << "))\n";
        out << "(boundary (path pcb 0 0 0 " << size << " 0 " << size << ' ' << size << " 0 " << size << " 0 0))\n" << structure
            << "(via V) (rule (width 200) (clearance 200) (clearance 50 (type smd_smd))))\n(placement\n";
        for (std::size_t i = 0; i < pins.size(); ++i)
            out << "(component " << (pins[i].through ? "TH" : "SMD") << " (place P" << i << ' ' << pins[i].x << ' ' << pins[i].y << ' '
                << (pins[i].back ? "back" : "front") << " 0))\n";
        out << ")\n(library (image TH (pin Hole 1 0 0)) (image SMD (pin Pad 1 0 0))\n(padstack Pad (shape (rect L0 -300 -300 300 300)))\n(padstack Hole";
        for (std::size_t i = 0; i < layers.size(); ++i) out << " (shape (circle L" << i << " 1000))";
        out << ")\n(padstack V";
        for (std::size_t i = 0; i < layers.size(); ++i) out << " (shape (circle L" << i << " 600))";
        out << "))\n(network\n";
        std::vector<std::string> done;
        for (const Pin& p : pins) {
            bool seen = false;
            for (const auto& d : done) seen |= d == p.net;
            if (seen) continue;
            done.push_back(p.net);
            out << "(net " << p.net << " (pins";
            for (std::size_t i = 0; i < pins.size(); ++i)
                if (pins[i].net == p.net) out << " P" << i << "-1";
            out << "))\n";
        }
        out << "))\n";
        return out.str();
    }
    router::Board board() const { return router::read_dsn(text()); }
};
