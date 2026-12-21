// BR.6: the maths of the UV mode (tools/texturing/uv_manip).
#include <doctest.h>

#include <cmath>

#include "doc/edit.h"
#include "doc/io.h"
#include "tools/texturing/uv_manip.h"

using namespace native;
namespace tex = native::tools::tex;
namespace tp = core::texplan;

namespace {

const tex::InfoFn kInfo = [](const std::string&) -> const tp::TexInfo* {
    static tp::TexInfo i = [] {
        tp::TexInfo t;
        t.path = "dev/grey";
        t.width = t.height = 64;
        return t;
    }();
    return &i;
};

// two floor slabs side by side (tops at y = 1) and a wall standing on the first
std::shared_ptr<const doc::DocumentVersion> floorDoc() {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::Entity w;
    w.id = "w";
    w.classname = "worldspawn";
    w.brushes.push_back(core::Brush::makeBox("a", {0, 0, 0}, {4, 1, 4}, "dev/grey"));
    w.brushes.push_back(core::Brush::makeBox("b", {4, 0, 0}, {8, 1, 4}, "dev/grey"));
    REQUIRE(ed.addEntity(w));
    const auto v = ed.finish();
    REQUIRE(v);
    return v;
}

tex::FaceRef top(const doc::DocumentVersion& d, const std::string& brush) {
    const tex::FaceRef probe{"w", brush, 0};
    const core::Brush* b = tex::findBrushOf(d, probe);
    REQUIRE(b);
    for (const core::BrushFace& f : b->faces)
        if (b->faceNormal(f).y > 0.9) return {"w", brush, f.id};
    FAIL("no top face");
    return probe;
}

tex::V2 drawnUv(const doc::DocumentVersion& d, const tex::FaceRef& f, const tex::V3& at) {
    return tp::faceUvAt(*tex::findBrushOf(d, f), *tex::findFace(d, f), kInfo)(at);
}

bool sameTexel(const tex::V2& a, const tex::V2& b) { return std::fabs(a[0] - b[0]) < 1e-6 && std::fabs(a[1] - b[1]) < 1e-6; }

} // namespace

TEST_CASE("uv manip: dragging shifts, turns and stretches the texture with the pointer; coplanar faces stay continuous (BR.6)") {
    const auto doc = floorDoc();
    const tex::FaceRef a = top(*doc, "a"), b = top(*doc, "b");
    const std::vector<tex::FaceRef> group = tex::uvGroup(*doc, a, {a, b}, kInfo);
    REQUIRE(group.size() == 2);
    const auto plane = tex::uvPlaneOf(*doc, a, kInfo);
    REQUIRE(plane);
    const auto box = tex::uvBox(*doc, *plane, group);
    REQUIRE(box);
    CHECK(box->centre[0] == doctest::Approx(4));   // around both slabs
    CHECK(box->centre[2] == doctest::Approx(2));
    REQUIRE(box->handle(*plane, 1, 1));

    const tex::V3 from{1, 1, 1}, to{1.5, 1, 1.25}, seam{4, 1, 2};
    const auto edit = [&](const tex::UvGrab& grab, const tex::V3& f, const tex::V3& t, const tex::UvModifiers& m, std::string* text = nullptr) {
        const tex::Projection p = tex::uvDrag(*plane, *box, grab, f, t, m, text);
        const tools::BrushEdit e = tex::uvEditGroup(doc, a, group, p, kInfo);
        REQUIRE(e.version);
        CHECK(sameTexel(drawnUv(*e.version, a, seam), drawnUv(*e.version, b, seam)));   // no break at the joint
        return e.version;
    };

    std::string text;
    const auto shifted = edit({tex::UvGrabKind::Shift}, from, to, {true, false, false}, &text);
    CHECK(sameTexel(drawnUv(*shifted, a, to), drawnUv(*doc, a, from)));   // what was under the pointer still is
    CHECK(sameTexel(drawnUv(*shifted, b, {6, 1, 2}), drawnUv(*doc, b, {5.5, 1, 1.75})));
    CHECK(text.find("shift") == 0);
    // snapped: whole texels
    const tex::Projection snapped = tex::uvDrag(*plane, *box, {tex::UvGrabKind::Shift}, from, {1.013, 1, 1}, {});
    CHECK(std::fabs(std::remainder((snapped.shift[0] - plane->projection.shift[0]) * 64, 1.0)) < 1e-9);

    // a quarter turn about the centre carries the point under the pointer round
    const tex::V3 c = box->centre, east{c[0] + 1, 1, c[2]}, north{c[0], 1, c[2] - 1};
    const auto turned = edit({tex::UvGrabKind::Rotate}, east, north, {}, &text);
    CHECK(sameTexel(drawnUv(*turned, a, north), drawnUv(*doc, a, east)));
    CHECK(sameTexel(drawnUv(*turned, a, c), drawnUv(*doc, a, c)));
    CHECK(text == "rotate 90");

    // a corner drag stretches both axes, the opposite corner stays
    const tex::V3 handle = *box->handle(*plane, 1, 1), anchor = *box->handle(*plane, -1, -1);
    const tex::V3 half{(handle[0] + anchor[0]) / 2, 1, (handle[2] + anchor[2]) / 2};
    const auto stretched = edit({tex::UvGrabKind::Scale, 1, 1}, handle, half, {}, &text);
    CHECK(sameTexel(drawnUv(*stretched, a, half), drawnUv(*doc, a, handle)));
    CHECK(sameTexel(drawnUv(*stretched, a, anchor), drawnUv(*doc, a, anchor)));
    CHECK(text == "scale 0.50 x 0.50");
    // an edge drag stretches one axis; Ctrl makes it uniform
    const tex::Projection one = tex::uvDrag(*plane, *box, {tex::UvGrabKind::Scale, 1, 0}, *box->handle(*plane, 1, 0), c, {});
    CHECK(one.scale[0] == doctest::Approx(plane->projection.scale[0] * 0.5));
    CHECK(one.scale[1] == doctest::Approx(plane->projection.scale[1]));
    const tex::Projection both = tex::uvDrag(*plane, *box, {tex::UvGrabKind::Scale, 1, 0}, *box->handle(*plane, 1, 0), c, {false, false, true});
    CHECK(both.scale[1] == doctest::Approx(plane->projection.scale[1] * 0.5));

    // a mirrored face turns the same way on screen
    const tools::BrushEdit mirrored = tex::editProjection(doc, {doc::SelRef::face(a.entityId, a.brushId, a.faceId)}, "Mirror",
        [](const tex::Projection& p, const core::Brush&, const core::BrushFace&) { return tex::mirrorAxis(p, 0); }, kInfo);
    REQUIRE(mirrored.version);
    const auto mplane = tex::uvPlaneOf(*mirrored.version, a, kInfo);
    const tex::Projection mp = tex::uvDrag(*mplane, *box, {tex::UvGrabKind::Rotate}, east, north, {});
    CHECK(sameTexel(tex::uvAt(*mplane, mp, north), tex::uvAt(*mplane, mplane->projection, east)));
}

TEST_CASE("uv manip: cylindrical wrap goes round a whole number of times with no break at the corners, and leaves the caps alone") {
    const auto doc = floorDoc();
    const std::vector<doc::SelRef> sels{doc::SelRef::brush("w", "a")};
    const tools::BrushEdit e = tex::wrapTexture(doc, sels, false, kInfo);
    REQUIRE(e.version);
    const core::Brush* b = tex::findBrushOf(*e.version, {"w", "a", 0});
    REQUIRE(b);
    // the four side faces: at a shared upright edge the two drawn texels differ by whole repeats at most
    std::vector<tex::FaceRef> sides;
    for (const core::BrushFace& f : b->faces)
        if (std::fabs(b->faceNormal(f).y) < 0.5) sides.push_back({"w", "a", f.id});
    REQUIRE(sides.size() == 4);
    size_t joints = 0;
    for (const tex::V3 edge : {tex::V3{0, 0.5, 0}, tex::V3{4, 0.5, 0}, tex::V3{0, 0.5, 4}, tex::V3{4, 0.5, 4}}) {
        std::vector<tex::V2> at;
        for (const tex::FaceRef& f : sides) {
            const core::BrushFace* face = tex::findFace(*e.version, f);
            const tex::V3 n = tp::faceNormalOf(*b, *face);
            const core::Vec3 corner = b->vertices[face->loop.front()];
            if (std::fabs(n[0] * (edge[0] - corner.x) + n[2] * (edge[2] - corner.z)) < 1e-6) at.push_back(drawnUv(*e.version, f, edge));
        }
        REQUIRE(at.size() == 2);
        const double du = at[0][0] - at[1][0], dv = at[0][1] - at[1][1];
        CHECK(std::fabs(du - std::round(du)) < 1e-6);
        CHECK(std::fabs(dv) < 1e-6);
        ++joints;
    }
    CHECK(joints == 4);
    const tex::FaceRef cap = top(*doc, "a");
    CHECK(tex::findFace(*e.version, cap)->uvs.size() == tex::findFace(*doc, cap)->uvs.size());
    CHECK(tex::wrapTexture(doc, sels, true, kInfo).version);
}
