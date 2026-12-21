// BR.3 / BR.5: a brush from a face outline: hexagon, triangle, slanted face, negative height; the texture of the face continues on the sides.
#include <doctest.h>

#include <cmath>

#include "tools/face_prism.h"
#include "tools/mesh/ops.h"
#include "tools/texturing/surface.h"

using namespace native;

namespace {

// A prism over a regular polygon of `n` corners in the XZ plane, 1 m high (the top face is the one extruded).
core::Brush polygonPrism(int n) {
    core::Brush b;
    b.id = "p";
    for (int y = 0; y < 2; ++y)
        for (int i = 0; i < n; ++i) {
            const double a = -2.0 * 3.14159265358979323846 * i / n;
            b.vertices.push_back({2 * std::cos(a), static_cast<double>(y), 2 * std::sin(a)});
        }
    core::BrushFace top, bottom;
    top.id = 0;
    bottom.id = 1;
    for (int i = 0; i < n; ++i) {
        top.loop.push_back(static_cast<uint32_t>(n + i));
        bottom.loop.push_back(static_cast<uint32_t>(n - 1 - i));
    }
    top.texture = "wall/top";
    b.faces = {top, bottom};
    for (int i = 0; i < n; ++i) {
        core::BrushFace f;
        f.id = static_cast<uint32_t>(2 + i);
        const uint32_t j = static_cast<uint32_t>((i + 1) % n);
        f.loop = {static_cast<uint32_t>(i), j, static_cast<uint32_t>(n) + j, static_cast<uint32_t>(n + i)};
        b.faces.push_back(f);
    }
    if (b.signedVolume() < 0)
        for (core::BrushFace& f : b.faces) std::reverse(f.loop.begin(), f.loop.end());
    return b;
}

const core::BrushFace& faceWithNormal(const core::Brush& b, double y) {
    for (const core::BrushFace& f : b.faces)
        if (std::fabs(b.faceNormal(f).y - y) < 1e-6) return f;
    FAIL("no such face");
    return b.faces[0];
}

}   // namespace

TEST_CASE("face prism: the outline of a hexagon or a triangle becomes a new convex brush, outwards and inwards") {
    for (const int n : {3, 6}) {
        const core::Brush source = polygonPrism(n);
        const uint32_t top = faceWithNormal(source, 1).id;
        const double area = source.signedVolume();   // 1 m high: the volume is the area
        for (const double h : {2.0, -0.5}) {
            const tools::FacePrism r = tools::facePrism(source, top, h, "new", "wall/cap", {});
            REQUIRE(r.brush);
            CHECK(r.brush->id == "new");
            CHECK(r.brush->faces.size() == static_cast<size_t>(n) + 2);
            CHECK(tools::mesh::isProperSolid(*r.brush));
            CHECK_FALSE(r.brush->checkConvexSolid().has_value());
            CHECK(r.brush->signedVolume() == doctest::Approx(area * std::fabs(h)));
            core::Vec3 lo, hi;
            REQUIRE(r.brush->bounds(lo, hi));
            CHECK(lo.y == doctest::Approx(std::min(1.0, 1.0 + h)));
            CHECK(hi.y == doctest::Approx(std::max(1.0, 1.0 + h)));
            CHECK(r.brush->faces[0].texture == "wall/cap");
            CHECK(r.brush->faces[1].texture == "wall/top");
        }
    }
}

TEST_CASE("face prism: a slanted face keeps its normal; the texture projection continues; refusals") {
    core::Brush wedge = core::Brush::makeBox("w", {0, 0, 0}, {2, 2, 2}, "wall/a");
    for (core::Vec3& v : wedge.vertices)
        if (v.y > 1 && v.x > 1) v.y = 1;   // the top slopes down along +x
    const core::BrushFace* slope = nullptr;
    for (const core::BrushFace& f : wedge.faces)
        if (wedge.faceNormal(f).y > 0.5) slope = &f;
    REQUIRE(slope);
    core::texplan::Projection p;
    p.scale = {4, 4};
    for (core::BrushFace& f : wedge.faces)
        if (f.id == slope->id) f = tools::tex::withProjection(wedge, f, p);
    const tools::FacePrism r = tools::facePrism(wedge, slope->id, 1, "new", "wall/cap", {});
    REQUIRE(r.brush);
    CHECK(tools::mesh::isProperSolid(*r.brush));
    const core::Vec3 n = wedge.faceNormal(*slope);
    const core::Vec3 cap = r.brush->faceNormal(r.brush->faces[0]);
    CHECK(cap.x == doctest::Approx(n.x));
    CHECK(cap.y == doctest::Approx(n.y));
    CHECK(tools::tex::hasProjection(r.brush->faces[2]));
    CHECK(tools::tex::projectionOfFace(r.brush->faces[2], {}).scale[0] == doctest::Approx(4));
    CHECK_FALSE(tools::tex::hasProjection(r.brush->faces[0]));

    CHECK(tools::facePrism(wedge, slope->id, 0, "new", "", {}).error == "Give the new brush a height");
    CHECK(tools::facePrism(wedge, 99, 1, "new", "", {}).error == "That face is gone");
}

TEST_CASE("face prism: preview lines of the base, the top and the edges") {
    const std::vector<core::Vec3> triangle{{0, 0, 0}, {1, 0, 0}, {0, 0, 1}};
    CHECK(tools::prismLines(triangle, {0, 1, 0}, 0).size() == 3 * 6);
    CHECK(tools::prismLines(triangle, {0, 1, 0}, 2).size() == 9 * 6);
}
