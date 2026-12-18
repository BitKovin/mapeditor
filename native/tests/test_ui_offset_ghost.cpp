// DX.16b: the ghost preview of the open pose (ui/offset_ghost), the MainWindow's offsetGhostNow / preview flag / progress and the Details panel's
// Preview checkbox and Progress slider. Offscreen native_tests.
#include <doctest.h>

#include <QCheckBox>
#include <QSlider>
#include <QTemporaryDir>

#include <cmath>
#include <fstream>
#include <string>
#include <vector>

#include "core/entdef.h"
#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "scene/point_box.h"
#include "tools/offsets.h"
#include "ui/details_panel.h"
#include "ui/main_window.h"
#include "ui/offset_ghost.h"

using namespace native;
using V3 = scene::V3;

namespace {

// The class box of the test definitions in editor space (a 1 m cube around the origin).
const core::EntityDefinitions& defs() {
    static const core::EntityDefinitions d = core::parseEntityDefinitions(R"(<classes>
<group name="mover_test" color="1 1 1">
A test brush class with the two offset keys.
    <positionOffset key="targetLocation" name="Target">m</positionOffset>
    <rotationOffset key="rotationOffset" name="Turn">degrees</rotationOffset>
</group>
<point name="still_test" color="1 1 1" box="-16 -16 -16 16 16 16">
A test point class without offset keys.
</point>
</classes>)");
    return d;
}

V3 v3(const core::Vec3& v) { return {v.x, v.y, v.z}; }
bool near(const V3& a, const V3& b, double eps = 1e-6) {
    for (int i = 0; i < 3; ++i)
        if (std::fabs(a[static_cast<size_t>(i)] - b[static_cast<size_t>(i)]) >= eps) return false;
    return true;
}
// A ghost vertex position matches at least one of the expected points.
bool matchesAny(const render::LineVertex& lv, const std::vector<V3>& points) {
    const V3 p{lv.pos[0], lv.pos[1], lv.pos[2]};
    for (const V3& q : points)
        if (near(p, q)) return true;
    return false;
}

// The mover: a box brush 0..2 in every axis, the entity origin at the box's left edge (0, 1, 1).
core::Entity mover(const std::string& target, const std::string& roff) {
    core::Entity e;
    e.id = "m";
    e.classname = "mover_test";
    e.origin = core::Vec3(0, 1, 1);
    e.keyvalues["targetLocation"] = target;
    e.keyvalues["rotationOffset"] = roff;
    e.brushes.push_back(core::Brush::makeBox("mb", {0, 0, 0}, {2, 2, 2}));
    return e;
}

ui::Services services() {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    return sv;
}

// A window with the test definitions, a worldspawn, the mover brush entity and a still point entity.
struct WithMover {
    QTemporaryDir dir;
    ui::MainWindow window;
    explicit WithMover() : window(services()) {
        REQUIRE(dir.isValid());
        const std::string root = dir.path().toStdString();
        {
            std::ofstream out(root + "/entities.ent", std::ios::binary);
            REQUIRE(out.good());
            out << R"(<classes>
<group name="mover_test" color="1 1 1">
A test brush class with the two offset keys.
    <positionOffset key="targetLocation" name="Target">m</positionOffset>
    <rotationOffset key="rotationOffset" name="Turn">degrees</rotationOffset>
</group>
<point name="still_test" color="1 1 1" box="-16 -16 -16 16 16 16">
A test point class without offset keys.
</point>
</classes>)";
        }
        window.setAssetsRoot(root);
        window.loadEntityDefinitions();
        REQUIRE(window.entityDefinitions());
        const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
        REQUIRE(r.version);
        doc::VersionEditor ed(r.version);
        core::Entity w;
        w.id = "w";
        w.classname = "worldspawn";
        REQUIRE(ed.addEntity(w));
        REQUIRE(ed.addEntity(mover("0 0 2", "0 90 0")));
        core::Entity p;
        p.id = "p";
        p.classname = "still_test";
        REQUIRE(ed.addEntity(p));
        const auto v = ed.finish();
        REQUIRE(v);
        window.setDocument(v, true);
    }
};

} // namespace

TEST_CASE("offset ghost: offsetKeysOf gives the two key names of the class and nothing for a class without them") {
    const ui::OffsetKeys k = ui::offsetKeysOf(defs().find("mover_test"));
    CHECK(k.position == "targetLocation");
    CHECK(k.rotation == "rotationOffset");
    const ui::OffsetKeys none = ui::offsetKeysOf(defs().find("still_test"));
    CHECK(none.position.empty());
    CHECK(none.rotation.empty());
    const ui::OffsetKeys nullCls = ui::offsetKeysOf(nullptr);
    CHECK(nullCls.position.empty());
    CHECK(nullCls.rotation.empty());
}

TEST_CASE("offset ghost: a brush entity's ghost is the posed brush edges, faces and the move line") {
    const core::Entity e = mover("0 0 2", "0 90 0");
    const V3 origin{0, 1, 1}, T{0, 0, 2}, Roff{0, 90, 0};
    const ui::Ghost g = ui::offsetGhost(e, defs().find("mover_test"), scene::classBoxes(&defs()), 1.0);
    CHECK(g.lines.size() == 26);   // 12 box edges (24 vertices) + the move line (2)
    CHECK(g.fills.size() == 36);   // 12 triangles
    std::vector<V3> rest;
    for (const core::Vec3& v : e.brushes[0].vertices) rest.push_back(v3(v));
    REQUIRE(rest.size() == 8);
    for (size_t i = 0; i < 24; ++i)   // every ghost edge vertex is a brush vertex through posePoint
        CHECK(matchesAny(g.lines[i], [&] {
            std::vector<V3> posed;
            for (const V3& v : rest) posed.push_back(tools::posePoint(v, origin, T, Roff, 1.0));
            return posed;
        }()));
    CHECK(near(V3{g.lines[24].pos[0], g.lines[24].pos[1], g.lines[24].pos[2]}, origin));   // the move starts at the origin
    CHECK(near(V3{g.lines[25].pos[0], g.lines[25].pos[1], g.lines[25].pos[2]},
               tools::posePoint(origin, origin, T, Roff, 1.0)));
    for (const render::LineVertex& fv : g.fills)
        CHECK(matchesAny(fv, [&] {
            std::vector<V3> posed;
            for (const V3& v : rest) posed.push_back(tools::posePoint(v, origin, T, Roff, 1.0));
            return posed;
        }()));
}

TEST_CASE("offset ghost: at t = 0 with only the turn the ghost is the rest pose; both keys zero give an empty ghost") {
    const core::Entity e = mover("0 0 0", "0 90 0");
    const V3 origin{0, 1, 1};
    const ui::Ghost g = ui::offsetGhost(e, defs().find("mover_test"), scene::classBoxes(&defs()), 0.0);
    CHECK(g.lines.size() == 24);   // no move line: T is zero
    CHECK(g.fills.size() == 36);
    std::vector<V3> rest;
    for (const core::Vec3& v : e.brushes[0].vertices) rest.push_back(v3(v));
    for (const render::LineVertex& lv : g.lines) CHECK(matchesAny(lv, rest));
    for (const render::LineVertex& fv : g.fills) CHECK(matchesAny(fv, rest));
    const ui::Ghost zero = ui::offsetGhost(mover("0 0 0", "0 0 0"), defs().find("mover_test"), scene::classBoxes(&defs()), 1.0);
    CHECK(zero.lines.empty());
    CHECK(zero.fills.empty());
}

TEST_CASE("offset ghost: a point entity's ghost is its class box posed") {
    core::Entity e = mover("0 0 2", "0 90 0");
    e.brushes.clear();
    e.origin = core::Vec3(0, 0, 0);
    const V3 origin{0, 0, 0}, T{0, 0, 2}, Roff{0, 90, 0};
    const ui::Ghost g = ui::offsetGhost(e, defs().find("mover_test"), scene::classBoxes(&defs()), 1.0);
    CHECK(g.lines.size() == 26);
    CHECK(g.fills.size() == 36);
    const std::array<V3, 8> corners = scene::worldCorners(scene::pointBox(e, scene::classBoxes(&defs())));
    std::vector<V3> posed;
    for (const V3& c : corners) posed.push_back(tools::posePoint(c, origin, T, Roff, 1.0));
    for (size_t i = 0; i < 24; ++i) CHECK(matchesAny(g.lines[i], posed));
}

TEST_CASE("offset ghost: the window shows the ghost of the selected mover only, and the progress clamps") {
    WithMover f;
    f.window.selection().select(doc::SelRef::entity("m"));
    CHECK_FALSE(f.window.offsetGhostNow().lines.empty());
    CHECK_FALSE(f.window.offsetGhostNow().fills.empty());
    f.window.setOffsetPreview(false);
    CHECK(f.window.offsetGhostNow().lines.empty());
    f.window.setOffsetPreview(true);
    CHECK_FALSE(f.window.offsetGhostNow().lines.empty());
    f.window.selection().select(doc::SelRef::entity("p"));   // a class without offset keys
    CHECK(f.window.offsetGhostNow().lines.empty());
    f.window.selection().clear();
    CHECK(f.window.offsetGhostNow().lines.empty());
    f.window.selection().select(doc::SelRef::entity("m"));
    const ui::Ghost open = f.window.offsetGhostNow();
    f.window.setOffsetProgress(0.5);
    const ui::Ghost half = f.window.offsetGhostNow();
    REQUIRE(half.lines.size() == open.lines.size());
    bool differs = false;
    for (size_t i = 0; i < open.lines.size(); ++i)
        if (!near(V3{open.lines[i].pos[0], open.lines[i].pos[1], open.lines[i].pos[2]},
                  V3{half.lines[i].pos[0], half.lines[i].pos[1], half.lines[i].pos[2]}))
            differs = true;
    CHECK(differs);
    f.window.setOffsetProgress(7);
    CHECK(f.window.offsetProgress() == doctest::Approx(1.0));
    f.window.setOffsetProgress(-2);
    CHECK(f.window.offsetProgress() == doctest::Approx(0.0));
}

TEST_CASE("offset ghost: the Details panel has the Preview checkbox and the Progress slider, and moving the slider does not rebuild it") {
    WithMover f;
    f.window.selection().select(doc::SelRef::entity("m"));
    f.window.details()->refreshNow();
    auto* check = f.window.details()->findChild<QCheckBox*>(QStringLiteral("offsetPreview"));
    auto* slider = f.window.details()->findChild<QSlider*>(QStringLiteral("offsetProgress"));
    REQUIRE(check);
    REQUIRE(slider);
    CHECK(check->isChecked());
    CHECK(slider->value() == 100);
    slider->setValue(25);
    CHECK(f.window.offsetProgress() == doctest::Approx(0.25));
    CHECK(f.window.details()->findChild<QSlider*>(QStringLiteral("offsetProgress")) == slider);   // no rebuild: the same widget
    check->setChecked(false);
    CHECK_FALSE(f.window.offsetPreview());
    f.window.selection().select(doc::SelRef::entity("p"));   // no offset keys: no rows
    f.window.details()->refreshNow();
    CHECK(f.window.details()->findChild<QCheckBox*>(QStringLiteral("offsetPreview")) == nullptr);
    CHECK(f.window.details()->findChild<QSlider*>(QStringLiteral("offsetProgress")) == nullptr);
}
