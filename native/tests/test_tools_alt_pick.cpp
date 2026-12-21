// BR.1: Alt picks among the faces of the selected brushes only: hidden ones, and from beside the outline.
#include <doctest.h>

#include <algorithm>

#include "tools/alt_pick.h"

using namespace native;

namespace {

// A straight-down-the--Z orthographic view: 100 px per metre, x to the right, y up (screen y down).
tools::ScreenOfPoint front() {
    return [](const core::Vec3& p) { return std::optional<std::array<double, 2>>({p.x * 100, -p.y * 100}); };
}

core::Vec3 normalOf(const core::Brush& b, uint32_t id) {
    for (const core::BrushFace& f : b.faces)
        if (f.id == id) return b.faceNormal(f);
    return {0, 0, 0};
}

std::optional<tools::AltFacePick> at(const std::vector<const core::Brush*>& brushes, double x, double y, double radius = 24) {
    return tools::pickAltFace(brushes, {x, y, 50}, {0, 0, -1}, front(), x * 100, -y * 100, radius);
}

}   // namespace

TEST_CASE("alt pick: under the pointer the face turned to the viewer, whatever stands in front") {
    const core::Brush box = core::Brush::makeBox("a", {0, 0, 0}, {2, 2, 2});
    const auto hit = at({&box}, 1, 1);
    REQUIRE(hit);
    CHECK_FALSE(hit->outline);
    CHECK(normalOf(box, hit->faceId).z == doctest::Approx(1));
}

TEST_CASE("alt pick: beside the outline, the side of that side; too far away nothing") {
    const core::Brush box = core::Brush::makeBox("a", {0, 0, 0}, {2, 2, 2});
    const std::pair<core::Vec3, core::Vec3> sides[] = {
        {{2.1, 1, 0}, {1, 0, 0}}, {{-0.1, 1, 0}, {-1, 0, 0}}, {{1, 2.1, 0}, {0, 1, 0}}, {{1, -0.1, 0}, {0, -1, 0}}};
    for (const auto& [pointer, normal] : sides) {
        const auto hit = at({&box}, pointer.x, pointer.y);
        REQUIRE(hit);
        CHECK(hit->outline);
        const core::Vec3 n = normalOf(box, hit->faceId);
        CHECK(n.x == doctest::Approx(normal.x));
        CHECK(n.y == doctest::Approx(normal.y));
        CHECK(n.z == doctest::Approx(normal.z));
    }
    CHECK_FALSE(at({&box}, 2.5, 1));        // 50 px out, radius 24
    CHECK(at({&box}, 2.5, 1, 60));
}

TEST_CASE("alt pick: of several selected brushes the nearest one counts") {
    const core::Brush near = core::Brush::makeBox("near", {0, 0, 0}, {2, 2, 2});
    const core::Brush far = core::Brush::makeBox("far", {0, 0, -10}, {6, 2, -8});
    auto hit = at({&far, &near}, 1, 1);
    REQUIRE(hit);
    CHECK(hit->brush == 1);                 // in front of the other one
    hit = at({&far, &near}, 4, 1);
    REQUIRE(hit);
    CHECK(hit->brush == 0);                 // only the far one is under the pointer
    hit = at({&far, &near}, 6.1, 1);
    REQUIRE(hit);
    CHECK(hit->brush == 0);
    CHECK(normalOf(far, hit->faceId).x == doctest::Approx(1));
}

TEST_CASE("alt pick: from inside a brush the face ahead, seen from behind") {
    const core::Brush box = core::Brush::makeBox("a", {0, 0, 0}, {2, 2, 2});
    const auto hit = tools::pickAltFace({&box}, {1, 1, 1}, {0, 0, -1}, front(), 100, -100, 24);
    REQUIRE(hit);
    CHECK(normalOf(box, hit->faceId).z == doctest::Approx(-1));
}
