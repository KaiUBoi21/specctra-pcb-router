#pragma once

#include <functional>

#include "router/board.hpp"

namespace router {

struct Options {
    double pitch = 0;           // um, 0 picks the lattice that fits the pads best
    double via_cost = 5000;     // um of track that one via is worth
    int max_iterations = 60;
    int patience = 15;          // iterations without progress before giving up
    int cleanup_passes = 2;
};

struct Progress {
    int iteration = 0;
    int ripped = 0;       // nets rerouted in this iteration
    int conflicted = 0;   // nets that still violate clearance afterwards
};

struct RouteResult {
    Routing routing;
    double pitch = 0;
    int iterations = 0;
    std::vector<std::string> incomplete;  // nets with at least one missing connection
};

// The callback sees the unfinished routing after each iteration.
RouteResult route(const Board&, const Options& = {}, const std::function<void(const Progress&, const Routing&)>& = {});

}  // namespace router
