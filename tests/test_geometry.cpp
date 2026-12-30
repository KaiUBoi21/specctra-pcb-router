#include <gtest/gtest.h>

#include "router/geometry.hpp"

using namespace router;

TEST(Geometry, SegmentsAndCircles) {
    const Shape track{{{0, 0}, {10, 0}}, 1, false}, circle{{{5, 6}}, 2, false};
    EXPECT_DOUBLE_EQ(distance(track, circle), 3);
    EXPECT_DOUBLE_EQ(distance(Point{13, 4}, track), 4);
    EXPECT_DOUBLE_EQ(distance(track, Shape{{{5, -5}, {5, 5}}, 1, false}), 0);
}

TEST(Geometry, PolygonContainsAndSeparates) {
    const Shape square{{{0, 0}, {10, 0}, {10, 10}, {0, 10}}, 0, true};
    EXPECT_DOUBLE_EQ(distance(Point{5, 5}, square), 0);
    EXPECT_DOUBLE_EQ(distance(square, Shape{{{5, 5}}, 1, false}), 0);
    EXPECT_DOUBLE_EQ(distance(Point{13, 14}, square), 5);
    EXPECT_DOUBLE_EQ(distance(square, Shape{{{20, 0}, {20, 10}}, 2, false}), 8);
}

TEST(Geometry, OutlineIsHollow) {
    const Shape loop{{{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}}, 0, false};
    EXPECT_DOUBLE_EQ(distance(Point{5, 4}, loop), 4);
}
