#include "router/geometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace router {

namespace {

double cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }

bool properly_cross(Point a, Point b, Point c, Point d) {
    const double p = cross(b - a, c - a), q = cross(b - a, d - a);
    const double r = cross(d - c, a - c), s = cross(d - c, b - c);
    return ((p > 0) != (q > 0)) && ((r > 0) != (s > 0)) && p != 0 && q != 0 && r != 0 && s != 0;
}

double distance(Point a, Point b, Point c, Point d) {
    if (properly_cross(a, b, c, d)) return 0;
    return std::min({distance(a, c, d), distance(b, c, d), distance(c, a, b), distance(d, a, b)});
}

// Calls f for each skeleton segment. A lone point is a zero-length segment.
template <class F>
void for_each_segment(const Shape& s, F&& f) {
    const std::size_t n = s.points.size();
    if (n == 1) f(s.points[0], s.points[0]);
    for (std::size_t i = 0; i + 1 < n; ++i) f(s.points[i], s.points[i + 1]);
    if (s.filled && n > 2) f(s.points[n - 1], s.points[0]);
}

}  // namespace

Box Shape::bounds() const {
    Box b{points.front(), points.front()};
    for (const Point& p : points) {
        b.lo = {std::min(b.lo.x, p.x), std::min(b.lo.y, p.y)};
        b.hi = {std::max(b.hi.x, p.x), std::max(b.hi.y, p.y)};
    }
    return b.grown(radius);
}

double distance(Point p, Point a, Point b) {
    const Point d = b - a, v = p - a;
    const double length2 = d.x * d.x + d.y * d.y;
    const double t = length2 > 0 ? std::clamp((v.x * d.x + v.y * d.y) / length2, 0.0, 1.0) : 0.0;
    return std::hypot(v.x - t * d.x, v.y - t * d.y);
}

bool inside(Point p, const std::vector<Point>& poly) {
    bool in = false;
    for (std::size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i].y > p.y) != (poly[j].y > p.y) &&
            p.x < (poly[j].x - poly[i].x) * (p.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
            in = !in;
    return in;
}

double distance(Point p, const Shape& s) {
    if (s.filled && inside(p, s.points)) return 0;
    double best = std::numeric_limits<double>::infinity();
    for_each_segment(s, [&](Point a, Point b) { best = std::min(best, distance(p, a, b)); });
    return std::max(0.0, best - s.radius);
}

double distance(const Shape& s, const Shape& t) {
    if (s.filled && inside(t.points[0], s.points)) return 0;
    if (t.filled && inside(s.points[0], t.points)) return 0;
    double best = std::numeric_limits<double>::infinity();
    for_each_segment(s, [&](Point a, Point b) {
        for_each_segment(t, [&](Point c, Point d) { best = std::min(best, distance(a, b, c, d)); });
    });
    return std::max(0.0, best - s.radius - t.radius);
}

}  // namespace router
