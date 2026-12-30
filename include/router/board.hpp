#pragma once

#include <string>
#include <vector>

#include "router/geometry.hpp"
#include "router/sexpr.hpp"

namespace router {

struct LayerShape {
    int layer;
    Shape shape;
};

struct Pad {
    std::string name;  // component-pin
    int net = -1;      // -1 when the design gives it no net
    std::vector<LayerShape> copper;
};

struct NetClass {
    std::string name;
    double width = 0, clearance = 0;
    int via = 0;
};

struct ViaType {
    std::string name;
    double diameter = 0;
};

struct Net {
    std::string name;
    int net_class = 0;
    std::vector<int> pads;
};

struct Layer {
    std::string name;
    bool routable = true;  // false for a power layer that carries a plane
};

// Copper pour on a power layer. Pads and vias of its net that touch the layer
// inside the outline are joined by it.
struct Plane {
    int net, layer;
    std::vector<Point> outline;
};

// Coordinates are micrometres with y pointing up, as in the DSN file.
struct Board {
    std::string name;
    std::vector<Layer> layers;
    std::vector<std::vector<Point>> outlines;
    std::vector<LayerShape> keepouts;
    std::vector<Pad> pads;
    std::vector<Net> nets;
    std::vector<NetClass> classes;
    std::vector<ViaType> vias;
    std::vector<Plane> planes;

    // Connections needed to join every net.
    int connections() const;
};

Board read_dsn(std::string_view text);

struct Wire {
    int net, layer;
    std::vector<Point> path;
};

struct Via {
    int net;
    Point at;
};

struct Routing {
    std::vector<Wire> wires;
    std::vector<Via> vias;
    double length() const;
};

std::string write_ses(const Board&, const Routing&);
std::string write_svg(const Board&, const Routing&, const std::string& caption = "");

// Exact geometric check that shares no code with the routing grid.
struct CheckReport {
    std::vector<std::string> violations;  // clearance, outline, and keepout
    int unconnected = 0;                  // connections still missing
};
CheckReport check(const Board&, const Routing&);

}  // namespace router
