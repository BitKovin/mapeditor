// BR.4: the outline of placed points (refusals, the split of a concave one) and the prism over it.
#include <doctest.h>

#include <cmath>

#include "tools/outline.h"

using namespace native;
using tools::Point2;

namespace {
double area(const std::vector<Point2>& p) {
    double s = 0;
    for (size_t i = 0; i < p.size(); ++i) s += p[i][0] * p[(i + 1) % p.size()][1] - p[(i + 1) % p.size()][0] * p[i][1];
    return std::fabs(s) / 2;
}
const std::vector<Point2> kL{{0, 0}, {4, 0}, {4, 1}, {1, 1}, {1, 3}, {0, 3}};
} // namespace

TEST_CASE("outline: collinear, crossing and concave outlines are refused with a reason") {
    CHECK(tools::outlineProblem({{0, 0}, {1, 0}}) == "Place at least three points");
    CHECK(tools::outlineProblem({{0, 0}, {1, 0}, {2, 0}}) == "The points are on one line");
    CHECK(tools::outlineProblem({{0, 0}, {2, 2}, {2, 0}, {0, 2}}) == "The outline crosses itself");
    CHECK(tools::outlineProblem(kL).find("concave") != std::string::npos);
    CHECK(tools::outlineProblem(kL, false).empty());
    CHECK(tools::outlineProblem({{0, 0}, {1, 0}, {1, 1}, {0, 1}}).empty());
    CHECK(tools::outlineProblem({{0, 0}, {0, 1}, {1, 1}, {1, 0}}).empty());           // either winding
    CHECK(tools::outlineProblem({{0, 0}, {1, 0}, {2, 0}, {2, 1}, {0, 1}}).empty());   // a point in the middle of a side
}

TEST_CASE("outline: a concave outline splits into convex pieces that cover it") {
    for (const std::vector<Point2>& outline : {kL, std::vector<Point2>{{0, 0}, {6, 0}, {6, 4}, {4, 4}, {4, 2}, {2, 2}, {2, 4}, {0, 4}}}) {
        const auto pieces = tools::splitConvex(outline);
        REQUIRE(pieces.size() >= 2);
        CHECK(pieces.size() <= 3);
        double total = 0;
        for (const auto& p : pieces) {
            CHECK(tools::isConvexOutline(p));
            total += area(p);
        }
        CHECK(total == doctest::Approx(area(outline)));
    }
    CHECK(tools::splitConvex({{0, 0}, {1, 1}, {2, 2}}).empty());
    CHECK(tools::splitConvex({{0, 0}, {1, 0}, {1, 1}, {0, 1}}).size() == 1);
}

TEST_CASE("outline: the prism over an outline is a convex solid, up or down") {
    const std::vector<core::Vec3> pentagon{{0, 0, 0}, {2, 0, 0}, {3, 0, -1}, {1, 0, -2}, {-1, 0, -1}};
    for (const double h : {1.5, -1.5}) {
        const auto b = tools::prismFromOutline("p", pentagon, {0, 1, 0}, h, "dev/a");
        REQUIRE(b);
        CHECK(b->faces.size() == 7);
        CHECK_FALSE(b->checkConvexSolid().has_value());
        core::Vec3 lo, hi;
        REQUIRE(b->bounds(lo, hi));
        CHECK(lo.y == doctest::Approx(std::min(0.0, h)));
        CHECK(hi.y == doctest::Approx(std::max(0.0, h)));
    }
    CHECK_FALSE(tools::prismFromOutline("p", pentagon, {0, 1, 0}, 0, "dev/a"));
    CHECK_FALSE(tools::prismFromOutline("p", {{0, 0, 0}, {1, 0, 0}}, {0, 1, 0}, 1, "dev/a"));
}
