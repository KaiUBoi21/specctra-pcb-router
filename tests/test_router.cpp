#include <gtest/gtest.h>

#include <cmath>
#include <algorithm>
#include <random>

#include "design.hpp"
#include "router/router.hpp"

using namespace router;

namespace {

void expect_clean(const Board& b, const RouteResult& r) {
    const auto report = check(b, r.routing);
    EXPECT_EQ(report.unconnected, 0);
    for (const auto& v : report.violations) ADD_FAILURE() << v;
}

}  // namespace

TEST(Router, StraightConnectionIsAsLongAsTheDistance) {
    Design d;
    d.pins = {{1000, 5000, "A"}, {9000, 5000, "A"}};
    const Board b = d.board();
    const auto r = route(b);
    expect_clean(b, r);
    EXPECT_EQ(r.routing.wires.size(), 1u);
    EXPECT_TRUE(r.routing.vias.empty());
    EXPECT_NEAR(r.routing.length(), 8000, 200);
}

TEST(Router, CrossingNetsUseTheSecondLayer) {
    Design d;
    // Walls stop either net from going around the other on the top layer.
    d.structure = "(keepout \"\" (rect L0 0 4000 4400 4400)) (keepout \"\" (rect L0 5600 4000 10000 4400))\n";
    d.pins = {{5000, 1000, "A"}, {5000, 9000, "A"}, {1000, 6000, "B"}, {9000, 6000, "B"}};
    const Board b = d.board();
    const auto r = route(b);
    expect_clean(b, r);
    EXPECT_EQ(r.routing.vias.size(), 2u);
}

TEST(Router, HighViaCostPrefersTheLongWayAround) {
    Design d;
    d.structure = "(keepout \"\" (rect L0 4900 0 5100 8000))\n";
    d.pins = {{4000, 1000, "A"}, {6000, 1000, "A"}};
    const Board b = d.board();
    Options cheap, dear;
    cheap.via_cost = 500;
    dear.via_cost = 50000;
    const auto with_vias = route(b, cheap), without = route(b, dear);
    expect_clean(b, with_vias);
    expect_clean(b, without);
    EXPECT_EQ(with_vias.routing.vias.size(), 2u);
    EXPECT_TRUE(without.routing.vias.empty());
    EXPECT_GT(without.routing.length(), 3 * with_vias.routing.length());
}

TEST(Router, RipUpResolvesAContestedGap) {
    Design d;
    d.layers = {"signal"};
    // Both nets prefer the center gap, which is wide enough for one track.
    d.structure = "(keepout \"\" (rect L0 1500 4900 4650 5100)) (keepout \"\" (rect L0 5350 4900 10000 5100))\n";
    d.pins = {{4400, 3000, "A"}, {4400, 7000, "A"}, {5600, 3000, "B"}, {5600, 7000, "B"}};
    const Board b = d.board();
    int iterations = 0;
    const auto r = route(b, {}, [&](const Progress& p, const Routing&) { iterations = p.iteration; });
    expect_clean(b, r);
    EXPECT_GT(iterations, 1);
}

TEST(Router, ImpossibleNetIsReportedNotForced) {
    Design d;
    d.layers = {"signal"};
    d.pins = {{1000, 5000, "A"}, {9000, 5000, "A"}};
    d.structure = "(keepout \"\" (rect L0 4900 0 5100 10000))\n";
    const Board b = d.board();
    const auto r = route(b);
    EXPECT_EQ(r.incomplete, std::vector<std::string>{"A"});
    EXPECT_EQ(check(b, r.routing).unconnected, 1);
    EXPECT_TRUE(check(b, r.routing).violations.empty());
}

TEST(Router, SurfacePadsReachAPlaneThroughVias) {
    Design d;
    d.layers = {"signal", "power", "signal"};
    d.structure = "(plane G (polygon L1 0 100 100 9900 100 9900 9900 100 9900))\n";
    d.pins = {{2000, 2000, "G"}, {8000, 8000, "G"}, {5000, 5000, "G", true}, {1000, 8000, "S"}, {9000, 2000, "S"}};
    const Board b = d.board();
    Options options;
    options.via_cost = 1000;  // cheaper than a track to the through-hole pad
    const auto r = route(b, options);
    expect_clean(b, r);
    EXPECT_EQ(r.routing.vias.size(), 2u);
    for (const Wire& w : r.routing.wires) EXPECT_NE(w.layer, 1);
}

TEST(Router, RandomBoardsNeverViolateClearance) {
    for (unsigned seed = 0; seed < 12; ++seed) {
        std::mt19937 rng(seed);
        Design d;
        d.size = 20000;
        // One pad per 2 mm slot, so the pads themselves are legal.
        std::vector<int> slots(81);
        for (int i = 0; i < 81; ++i) slots[i] = i;
        std::shuffle(slots.begin(), slots.end(), rng);
        for (int i = 0; i < 36; ++i)
            d.pins.push_back({2000.0 + 2000 * (slots[i] % 9) + rng() % 300, 2000.0 + 2000 * (slots[i] / 9) + rng() % 300,
                              "N" + std::to_string(i / 3), rng() % 2 == 0, rng() % 2 == 0});
        const Board b = d.board();
        SCOPED_TRACE(seed);
        expect_clean(b, route(b));
    }
}

TEST(Check, FindsClearanceShortEdgeAndOpenErrors) {
    Design d;
    d.pins = {{1000, 5000, "A"}, {9000, 5000, "A"}, {5000, 5000, "B"}};
    const Board b = d.board();
    Routing bad;
    bad.wires = {{0, 0, {{1000, 5000}, {9000, 5000}}}};
    EXPECT_EQ(check(b, bad).violations.size(), 1u);
    EXPECT_EQ(check(b, bad).unconnected, 0);
    bad.wires = {{0, 0, {{1000, 5000}, {1000, 150}}}};
    EXPECT_EQ(check(b, bad).violations.size(), 1u);
    EXPECT_EQ(check(b, bad).unconnected, 1);
}

TEST(Session, WritesScaledCoordinatesThatParse) {
    Design d;
    d.pins = {{1000, 5000, "\"Net-(A)\""}, {9000, 5000, "\"Net-(A)\""}};
    const Board b = d.board();
    Routing r;
    r.wires = {{0, 1, {{1000, 5000}, {2000.5, 5000}}}};
    r.vias = {{0, {2000.5, 5000}}};
    const Node routes = parse_sexpr(write_ses(b, r)).get("routes");
    const Node& net = routes.get("network_out").get("net");
    EXPECT_EQ(net.at(1), "Net-(A)");
    const Node& path = net.get("wire").get("path");
    EXPECT_EQ(path.at(1), "L1");
    EXPECT_EQ(path.at(2), "2000");
    EXPECT_EQ(path.at(5), "20005");
    EXPECT_EQ(net.get("via").at(1), "V");
}
