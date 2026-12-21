// tools/arrange: arrays, the mirrored copy, align, distribute, origin to centre.
#include <doctest.h>

#include <algorithm>

#include "doc/edit.h"
#include "doc/io.h"
#include "tools/arrange.h"
#include "tools/select_ops.h"

using namespace native;
using doc::SelRef;

namespace {

std::shared_ptr<const doc::DocumentVersion> docOf(const std::vector<core::Entity>& entities) {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    for (const core::Entity& e : entities) REQUIRE(ed.addEntity(e));
    const auto v = ed.finish();
    REQUIRE(v);
    return v;
}
core::Entity world(std::initializer_list<core::Brush> brushes) {
    core::Entity w;
    w.id = "w";
    w.classname = "worldspawn";
    w.brushes = brushes;
    return w;
}
core::Brush box(const char* id, core::Vec3 a, core::Vec3 b) { return core::Brush::makeBox(id, a, b, "dev/grey"); }

// the low and high corner of one object of a version
std::pair<tools::V3, tools::V3> boundsOf(const doc::DocumentVersion& d, const SelRef& r) {
    tools::V3 lo, hi;
    REQUIRE(tools::itemBounds(d, {r}, lo, hi));
    return {lo, hi};
}

} // namespace

TEST_CASE("arrange: an array steps each copy further, one edit, the copies selected") {
    const auto v = docOf({world({box("a", {0, 0, 0}, {1, 1, 1})})});
    const tools::EditResult r = tools::arrayCopies(v, {SelRef::brush("w", "a")}, 3, {2, 0, 0}, {});
    REQUIRE(r.ok());
    REQUIRE(r.select.size() == 3);
    CHECK(r.version->entities[0]->brushes.size() == 4);
    for (int k = 0; k < 3; ++k) CHECK(boundsOf(*r.version, r.select[static_cast<size_t>(k)]).first[0] == doctest::Approx(2.0 * (k + 1)));
    CHECK_FALSE(tools::arrayCopies(v, {}, 3, {2, 0, 0}, {}).ok());
    CHECK_FALSE(tools::arrayCopies(v, {SelRef::brush("w", "a")}, 0, {2, 0, 0}, {}).ok());
}

TEST_CASE("arrange: a radial array over a full turn spaces the original and the copies evenly") {
    const auto v = docOf({world({box("a", {4, 0, -1}, {6, 1, 1})})});
    const tools::EditResult r = tools::radialCopies(v, {SelRef::brush("w", "a")}, 3, 1, 360, {0, 0, 0}, {});
    REQUIRE(r.ok());
    REQUIRE(r.select.size() == 3);
    const auto [lo, hi] = boundsOf(*r.version, r.select[1]);   // half a turn: on the other side
    CHECK((lo[0] + hi[0]) / 2 == doctest::Approx(-5));
    CHECK((lo[2] + hi[2]) / 2 == doctest::Approx(0).epsilon(1e-6));
    // a part of a turn ends at that angle
    const tools::EditResult quarter = tools::radialCopies(v, {SelRef::brush("w", "a")}, 1, 1, 90, {0, 0, 0}, {});
    REQUIRE(quarter.ok());
    const auto q = boundsOf(*quarter.version, quarter.select[0]);
    CHECK((q.first[0] + q.second[0]) / 2 == doctest::Approx(0).epsilon(1e-6));
    CHECK(std::abs((q.first[2] + q.second[2]) / 2) == doctest::Approx(5));
}

TEST_CASE("arrange: the mirrored copy stands next to the original") {
    const auto v = docOf({world({box("a", {0, 0, 0}, {2, 1, 1})})});
    const tools::EditResult r = tools::mirrorCopy(v, {SelRef::brush("w", "a")}, 0, {});
    REQUIRE(r.ok());
    const auto [lo, hi] = boundsOf(*r.version, r.select[0]);
    CHECK(lo[0] == doctest::Approx(2));
    CHECK(hi[0] == doctest::Approx(4));
    CHECK(hi[1] == doctest::Approx(1));
}

TEST_CASE("arrange: align and distribute move whole objects on one axis") {
    core::Entity lamp;
    lamp.id = "lamp";
    lamp.classname = "light_point";
    lamp.origin = {20, 5, 0};
    const auto v = docOf({world({box("a", {0, 0, 0}, {2, 1, 1}), box("b", {3, 4, 0}, {4, 6, 1})}), lamp});
    const std::vector<SelRef> all{SelRef::brush("w", "a"), SelRef::brush("w", "b"), SelRef::entity("lamp")};
    const tools::EditResult low = tools::alignObjects(v, all, 1, tools::AlignTo::Min, {});
    REQUIRE(low.ok());
    for (const SelRef& s : all) CHECK(boundsOf(*low.version, s).first[1] == doctest::Approx(0));
    const tools::EditResult high = tools::alignObjects(v, all, 1, tools::AlignTo::Max, {});
    REQUIRE(high.ok());
    for (const SelRef& s : all) CHECK(boundsOf(*high.version, s).second[1] == doctest::Approx(6));

    const tools::EditResult spread = tools::distributeObjects(v, all, 0, {});
    REQUIRE(spread.ok());
    const auto middle = [&](const SelRef& s) {
        const auto [lo, hi] = boundsOf(*spread.version, s);
        return (lo[0] + hi[0]) / 2;
    };
    CHECK(middle(all[0]) == doctest::Approx(1));
    CHECK(middle(all[2]) == doctest::Approx(20));
    CHECK(middle(all[1]) == doctest::Approx(10.5));
    CHECK_FALSE(tools::alignObjects(v, {all[0]}, 0, tools::AlignTo::Min, {}).ok());
    CHECK_FALSE(tools::distributeObjects(v, {all[0], all[1]}, 0, {}).ok());
}

TEST_CASE("arrange: origin to centre moves a brush entity's origin, not its brushes") {
    core::Entity door;
    door.id = "door";
    door.classname = "func_door";
    door.brushes.push_back(box("d", {4, 0, 0}, {6, 4, 1}));
    const auto v = docOf({world({box("a", {0, 0, 0}, {1, 1, 1})}), door});
    const tools::EditResult r = tools::originToCentre(v, {SelRef::entity("door")});
    REQUIRE(r.ok());
    const core::Entity& e = r.version->entities[1]->typed;
    CHECK(e.origin.x == doctest::Approx(5));
    CHECK(e.origin.y == doctest::Approx(2));
    CHECK(boundsOf(*r.version, SelRef::entity("door")).first[0] == doctest::Approx(4));
    CHECK_FALSE(tools::originToCentre(v, {SelRef::brush("w", "a")}).ok());
}
