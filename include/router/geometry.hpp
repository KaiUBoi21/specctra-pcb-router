#pragma once

#include <vector>

namespace router {

struct Point {
    double x = 0, y = 0;
};

inline Point operator+(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
inline Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
inline Point operator*(Point a, double k) { return {a.x * k, a.y * k}; }

struct Box {
    Point lo, hi;
    Box grown(double by) const { return {{lo.x - by, lo.y - by}, {hi.x + by, hi.y + by}}; }
    bool overlaps(const Box& o) const { return lo.x <= o.hi.x && o.lo.x <= hi.x && lo.y <= o.hi.y && o.lo.y <= hi.y; }
};

// A point, polyline, or filled polygon swept by a disc. One point with a radius
// is a circle, two are a track segment or an oval pad.
struct Shape {
    std::vector<Point> points;
    double radius = 0;
    bool filled = false;

    Box bounds() const;
};

double distance(Point, Point a, Point b);
bool inside(Point, const std::vector<Point>& polygon);

// Gap between copper edges. Zero when touching or overlapping.
double distance(Point, const Shape&);
double distance(const Shape&, const Shape&);

}  // namespace router
