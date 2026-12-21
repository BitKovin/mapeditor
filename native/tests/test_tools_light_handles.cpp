// The drag handles of lights: where they are and what a pointer ray asks for.
#include <doctest.h>

#include <cmath>

#include "tools/light_handles.h"

using namespace native;

namespace {

scene::LightParams params(scene::LightKind kind, double radius, double outer = 35) {
    scene::LightParams p;
    p.kind = kind;
    p.radius = radius;
    p.outerAngle = outer;
    return p;
}

} // namespace

TEST_CASE("light handles: a point light's sits to the viewer's right, and dragging it sets the radius") {
    core::Entity e;
    e.origin = {1, 2, 3};
    const scene::LightParams p = params(scene::LightKind::Point, 4);
    const auto h = tools::lightHandles(e, p, {1, 0, 0});
    REQUIRE(h.size() == 1);
    CHECK(h[0].at.x == doctest::Approx(5));
    CHECK(h[0].at.y == doctest::Approx(2));
    // looking along -Z, the ray hits the plane through the light 6 m to its right
    const auto r = tools::lightRadiusDrag(e, p, {7, 2, 20}, {0, 0, -1}, {0, 0, -1}, 0.5);
    REQUIRE(r);
    CHECK(*r == doctest::Approx(6));
    CHECK(*tools::lightRadiusDrag(e, p, {1, 2, 20}, {0, 0, -1}, {0, 0, -1}, 0) == doctest::Approx(0.1));
    CHECK_FALSE(tools::lightConeDrag(e, p, {7, 2, 20}, {0, 0, -1}, {0, 0, -1}, 0));
    CHECK(tools::lightHandles(e, params(scene::LightKind::Directional, 4), {1, 0, 0}).empty());
}

TEST_CASE("light handles: a spot light has one at the end of its axis and one on the cone rim") {
    core::Entity e;   // no angles: it looks along +Z, its right is +X
    const scene::LightParams p = params(scene::LightKind::Spot, 10, 45);
    const auto h = tools::lightHandles(e, p, {0, 0, 1});
    REQUIRE(h.size() == 2);
    CHECK(h[0].at.z == doctest::Approx(10));
    CHECK(h[1].at.x == doctest::Approx(10));
    CHECK(h[1].at.z == doctest::Approx(10));
    // seen from above, the ray passes over the axis 6 m out
    const auto r = tools::lightRadiusDrag(e, p, {0, 20, 6}, {0, -1, 0}, {0, -1, 0}, 0);
    REQUIRE(r);
    CHECK(*r == doctest::Approx(6));
    CHECK_FALSE(tools::lightRadiusDrag(e, p, {0, 0, 30}, {0, 0, -1}, {0, 0, -1}, 0));
    // the pointer as far to the side as along the axis: 45 degrees; half as far: about 26.5
    const auto a = tools::lightConeDrag(e, p, {5, 20, 10}, {0, -1, 0}, {0, -1, 0}, 0.5);
    REQUIRE(a);
    CHECK(*a == doctest::Approx(26.5));
    CHECK(*tools::lightConeDrag(e, p, {100000, 20, 10}, {0, -1, 0}, {0, -1, 0}, 0.5) == doctest::Approx(89.9));
}
