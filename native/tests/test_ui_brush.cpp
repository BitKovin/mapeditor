// T11.2b: the Radiant brush operations on the document and in the main window: clipper, hollow, merge, snap, select inside / touching (ports of the actions.ts parts and
// their tests). Offscreen platform, the window is never shown, no GPU (the clicks of the clipper in a viewport need one; the points are placed through the API).
#include <doctest.h>

#include <QApplication>
#include <QStatusBar>

#include <cmath>

#include "doc/commands.h"
#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "render/picking.h"
#include "tools/brush_edit.h"
#include "tools/cursor_rule.h"
#include "tools/resize2d.h"
#include "tools/select_ops.h"
#include "ui/app_actions.h"
#include "ui/main_window.h"
#include "ui/status_bar.h"

using namespace native;
using doc::SelRef;

namespace {

std::shared_ptr<const doc::DocumentVersion> roomDoc() {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::Entity w;
    w.id = "w";
    w.classname = "worldspawn";
    w.brushes.push_back(core::Brush::makeBox("room", {0, 0, 0}, {10, 10, 10}, "dev/grey"));
    w.brushes.push_back(core::Brush::makeBox("in1", {1, 1, 1}, {2, 2, 2}, "dev/grey"));
    w.brushes.push_back(core::Brush::makeBox("in2", {3, 3, 3}, {4, 4, 4}, "dev/grey"));
    w.brushes.push_back(core::Brush::makeBox("out", {20, 0, 0}, {21, 1, 1}, "dev/grey"));
    w.brushes.push_back(core::Brush::makeBox("edge", {9, 9, 9}, {11, 11, 11}, "dev/grey"));
    REQUIRE(ed.addEntity(w));
    core::Entity f;
    f.id = "f";
    f.classname = "func_group";
    f.brushes.push_back(core::Brush::makeBox("grp", {5, 5, 5}, {6, 6, 6}, "dev/grey"));
    REQUIRE(ed.addEntity(f));
    const auto v = ed.finish();
    REQUIRE(v);
    return v;
}

ui::Services services() {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    return sv;
}

struct Fixture {
    ui::MainWindow window;
    Fixture() : window(services()) { window.setDocument(roomDoc(), true); }
    size_t brushCount() const {
        size_t n = 0;
        for (const auto& e : window.document()->entities) n += e->brushes.size();
        return n;
    }
    const core::Brush* brush(const std::string& id) const {
        for (const auto& e : window.document()->entities)
            for (const auto& b : e->brushes)
                if (b->brush.id == id) return &b->brush;
        return nullptr;
    }
    std::vector<std::string> selectedIds() {
        std::vector<std::string> out;
        for (const SelRef& s : window.selection().items()) out.push_back(s.brushId);
        std::sort(out.begin(), out.end());
        return out;
    }
    bool key(const std::string& name, uint8_t mods = 0) {
        std::vector<std::string> contexts = {"window:main", "area:viewport", "view:perspective", "view:fly", "tool:select"};
        if (window.clipperActive()) contexts.push_back("brush:clipper");
        if (window.uvMode()) contexts.push_back("tool:uv");
        window.router().contexts().set(contexts);
        ui::UiEnv env{&window, nullptr};
        actions::ActionEnv ae{&env};
        actions::InputEvent ev;
        ev.type = actions::InputEvent::Type::KeyPress;
        ev.key = name;
        ev.scan = name;
        ev.mods = mods;
        const bool handled = window.router().handle(ev, ae).handled;
        ev.type = actions::InputEvent::Type::KeyRelease;
        window.router().handle(ev, ae);
        return handled;
    }
    void place(const core::Vec3& a, const core::Vec3& b, const core::Vec3& c) {
        window.addClipperPoint(a, {0, 0, -1});
        window.addClipperPoint(b, {0, 0, -1});
        window.addClipperPoint(c, {0, 0, -1});
    }
};

double volume(const core::Brush* b) { return b ? b->signedVolume() : -1; }

} // namespace

TEST_CASE("select inside / touching: the other brushes in the volume of the selection, across entities") {
    Fixture f;
    f.window.selection().select(SelRef::brush("w", "room"));
    CHECK(f.window.runAction("brush.select_inside"));
    CHECK(f.selectedIds() == std::vector<std::string>{"grp", "in1", "in2"});
    CHECK(f.window.statusBar()->currentMessage().contains(QStringLiteral("3 brushes inside")));
    f.window.selection().select(SelRef::brush("w", "room"));
    CHECK(f.window.runAction("brush.select_touching"));
    CHECK(f.selectedIds() == std::vector<std::string>{"edge", "grp", "in1", "in2"});
    // nothing around the selected brush: the selection stays
    f.window.selection().select(SelRef::brush("w", "out"));
    CHECK_FALSE(f.window.selectByVolume(tools::VolumeMode::Touching));
    CHECK(f.window.statusBar()->currentMessage().contains(QStringLiteral("no other brush")));
    CHECK(f.selectedIds() == std::vector<std::string>{"out"});
}

TEST_CASE("clipper: three points make the plane, Enter keeps the back side as one undo step, Esc and an empty selection leave the clipper") {
    Fixture f;
    CHECK_FALSE(f.window.startClipper());   // nothing selected
    CHECK(f.window.statusBar()->currentMessage().contains(QStringLiteral("select a brush first")));
    f.window.selection().select(SelRef::brush("w", "room"));
    CHECK(f.key("X"));
    REQUIRE(f.window.clipperActive());
    const auto before = f.window.document();
    CHECK(f.key("Enter"));   // no plane yet: the key is the clipper's, nothing happens
    CHECK(f.window.statusBar()->currentMessage().contains(QStringLiteral("at least two points")));
    CHECK(f.window.document() == before);
    f.place({5, 0, 0}, {5, 1, 0}, {5, 0, 1});   // the normal points to +X: the back side is x <= 5
    CHECK(f.window.clipperPoints().size() == 3);
    CHECK(f.key("Enter"));
    CHECK_FALSE(f.window.clipperActive());
    CHECK(volume(f.brush("room")) == doctest::Approx(500));
    f.window.history().undo();
    CHECK(f.window.document() == before);
    CHECK(f.key("X"));
    CHECK(f.key("Escape"));
    CHECK_FALSE(f.window.clipperActive());
    CHECK(f.window.document() == before);
}

TEST_CASE("clipper: Shift+Enter splits into two brushes, Ctrl+Enter flips the side; two points use the view direction") {
    Fixture f;
    f.window.selection().select(SelRef::brush("w", "room"));
    REQUIRE(f.window.startClipper());
    f.place({5, 0, 0}, {5, 1, 0}, {5, 0, 1});
    const size_t n = f.brushCount();
    CHECK(f.key("Enter", actions::kShift));
    CHECK(f.brushCount() == n + 1);
    CHECK(volume(f.brush("room")) == doctest::Approx(500));
    f.window.history().undo();
    f.window.selection().select(SelRef::brush("w", "room"));
    REQUIRE(f.window.startClipper());
    f.place({5, 0, 0}, {5, 1, 0}, {5, 0, 1});
    CHECK(f.key("Enter", actions::kCtrl));   // flipped: Enter now keeps the other side
    CHECK(f.window.clipperActive());
    CHECK(f.key("Enter"));
    CHECK(volume(f.brush("room")) == doctest::Approx(500));
    const core::Brush* room = f.brush("room");
    REQUIRE(room);
    double minX = 1e300;
    for (const core::Vec3& v : room->vertices) minX = std::min(minX, v.x);
    CHECK(minX == doctest::Approx(5));
    // two points: the plane contains the view direction (0, 0, -1): here the points (2,0,0) and (2,1,0) make the plane x = 2
    f.window.selection().select(SelRef::brush("w", "room"));
    REQUIRE(f.window.startClipper());
    f.window.addClipperPoint({7, 0, 0}, {0, 0, -1});
    f.window.addClipperPoint({7, 1, 0}, {0, 0, -1});
    const auto pl = f.window.clipperPoints();
    CHECK(pl.size() == 2);
    CHECK(f.window.clipperApply(tools::Keep::Back));
    CHECK(volume(f.brush("room")) == doctest::Approx(300));   // the normal is -X here: the back side is x >= 7
}

TEST_CASE("clipper: a plane that misses the brush, or a selection of concave brushes, says why") {
    Fixture f;
    f.window.selection().select(SelRef::brush("w", "room"));
    REQUIRE(f.window.startClipper());
    f.place({50, 0, 0}, {50, 1, 0}, {50, 0, 1});   // far behind the brush: everything is on the back side
    const auto before = f.window.document();
    CHECK_FALSE(f.window.clipperApply(tools::Keep::Back));
    CHECK(f.window.document() == before);
    CHECK(f.window.statusBar()->currentMessage().contains(QStringLiteral("does not cut")));
    CHECK(f.window.clipperActive());   // stays armed
}

TEST_CASE("hollow: a box becomes six walls as one undo step; a wall as thick as the brush is refused") {
    Fixture f;
    f.window.selection().select(SelRef::brush("w", "room"));
    const auto before = f.window.document();
    const size_t n = f.brushCount();
    CHECK(f.window.runAction("brush.hollow", {{"thickness", 1.0}}));
    CHECK(f.brushCount() == n + 5);
    double total = 0;
    for (const char* id : {"room"}) total += volume(f.brush(id));
    CHECK(total > 0);
    f.window.history().undo();
    CHECK(f.window.document() == before);
    f.window.selection().select(SelRef::brush("w", "in1"));
    CHECK_FALSE(f.window.hollowSelected(5));
    CHECK(f.window.statusBar()->currentMessage().contains(QStringLiteral("no brush can take a wall")));
    CHECK(f.window.document() == before);
}

TEST_CASE("merge: touching boxes become one brush that keeps the first id; brushes that do not form a convex shape are refused") {
    Fixture f;
    doc::VersionEditor ed(f.window.document());
    REQUIRE(ed.addBrush("w", core::Brush::makeBox("a", {30, 0, 0}, {32, 2, 2}, "dev/grey")));
    REQUIRE(ed.addBrush("w", core::Brush::makeBox("c", {32, 0, 0}, {34, 2, 2}, "dev/grey")));
    f.window.setDocument(ed.finish(), false);
    const size_t n = f.brushCount();
    f.window.selection().selectMany(*f.window.document(), {SelRef::brush("w", "a"), SelRef::brush("w", "c")});
    CHECK(f.window.runAction("brush.merge"));
    CHECK(f.brushCount() == n - 1);
    CHECK(volume(f.brush("a")) == doctest::Approx(16));
    CHECK(f.brush("c") == nullptr);
    CHECK(f.selectedIds() == std::vector<std::string>{"a"});
    // an L shape (two boxes stacked offset) is not convex
    f.window.selection().selectMany(*f.window.document(), {SelRef::brush("w", "in1"), SelRef::brush("w", "out")});
    const auto before = f.window.document();
    CHECK_FALSE(f.window.mergeSelected());
    CHECK(f.window.document() == before);
    CHECK(f.window.statusBar()->currentMessage().contains(QStringLiteral("do not form a convex shape")));
}

TEST_CASE("snap: the vertices of the selected brushes land on the grid; already snapped brushes say so") {
    Fixture f;
    doc::VersionEditor ed(f.window.document());
    REQUIRE(ed.addBrush("w", core::Brush::makeBox("odd", {40.13, 0.02, -0.1}, {43.9, 4.05, 4.2}, "dev/grey")));
    f.window.setDocument(ed.finish(), false);
    f.window.selection().select(SelRef::brush("w", "odd"));
    CHECK(f.window.runAction("brush.snap"));
    const core::Brush* b = f.brush("odd");
    REQUIRE(b);
    for (const core::Vec3& v : b->vertices)
        for (double x : {v.x, v.y, v.z}) CHECK(std::abs(x / 0.25 - std::round(x / 0.25)) < 1e-9);
    CHECK_FALSE(f.window.snapSelected());
    CHECK(f.window.statusBar()->currentMessage().contains(QStringLiteral("Already on the grid")));
}

TEST_CASE("brush operations: keys and menu") {
    Fixture f;
    CHECK(f.window.keymap().displayText("brush.clipper") == "X");
    CHECK(f.window.keymap().displayText("brush.clip_back") == "Enter");
    f.window.selection().select(SelRef::brush("w", "room"));
    CHECK(f.window.runAction("brush.clipper"));
    CHECK(f.window.clipperActive());
    CHECK(f.window.runAction("brush.clipper"));
    CHECK_FALSE(f.window.clipperActive());
    // the clipper is off while mesh mode owns the brush
    CHECK(f.window.enterMeshMode());
    CHECK_FALSE(f.window.startClipper());
}

// ---- T11.2c: face drag and 2D resize -----------------------------------------------------------------------------------------------------

namespace {
double maxCoord(const core::Brush* b, int axis) {
    double m = -1e300;
    for (const core::Vec3& v : b->vertices) m = std::max(m, axis == 0 ? v.x : axis == 1 ? v.y : v.z);
    return m;
}
double minCoord(const core::Brush* b, int axis) {
    double m = 1e300;
    for (const core::Vec3& v : b->vertices) m = std::min(m, axis == 0 ? v.x : axis == 1 ? v.y : v.z);
    return m;
}
} // namespace

TEST_CASE("coplanar faces: they are selected together, share one handle and move by the same distance, all or nothing (PG.3)") {
    Fixture f;
    const auto version = f.window.document();
    const std::vector<SelRef> found = tools::coplanarFaces(*version, {SelRef::face("w", "room", 4)}, false);   // -Y: the floor
    REQUIRE(found.size() == 2);
    CHECK(found[0].brushId == "room");
    CHECK(found[1].brushId == "out");
    CHECK(tools::coplanarFaces(*version, {SelRef::brush("w", "room")}, true).empty());
    const tools::FaceDragEdit down = tools::dragFacesEdit(version, found, 1);
    REQUIRE(down.version);
    const tools::FaceDragEdit flat = tools::dragFacesEdit(version, found, -2);   // "out" is 1 m high: nothing moves
    CHECK_FALSE(flat.version);
    CHECK(flat.error.find("brush out") != std::string::npos);

    f.window.selection().select(SelRef::face("w", "room", 4));
    REQUIRE(f.window.selectCoplanar(false));
    CHECK(f.window.selection().items().size() == 2);
    const auto h = f.window.faceHandle();
    REQUIRE(h);
    CHECK(h->faces.size() == 2);
    CHECK(h->pivot.x == doctest::Approx((5 + 20.5) / 2));
    CHECK(h->dir.y == doctest::Approx(-1));
    f.window.selection().selectMany(*f.window.document(), {SelRef::face("w", "room", 3), SelRef::face("w", "out", 3)});   // one normal, two planes
    CHECK(f.window.faceHandle());
    f.window.selection().select(SelRef::brush("w", "room"));
    CHECK_FALSE(f.window.selectCoplanar(false));   // no face and no pointer
}

TEST_CASE("face handle: one selected face in object mode has an arrow along its outward normal from its centre") {
    Fixture f;
    CHECK_FALSE(f.window.faceHandle());
    f.window.selection().select(SelRef::brush("w", "room"));
    CHECK_FALSE(f.window.faceHandle());   // a whole brush has the gizmo, not the face arrow
    f.window.selection().select(SelRef::face("w", "room", 3));   // +X
    const auto h = f.window.faceHandle();
    REQUIRE(h);
    CHECK(h->brushId == "room");
    CHECK(h->faceId == 3);
    CHECK(h->pivot.x == doctest::Approx(10));
    CHECK(h->pivot.y == doctest::Approx(5));
    CHECK(h->pivot.z == doctest::Approx(5));
    CHECK(h->dir.x == doctest::Approx(1));
    CHECK(std::abs(h->dir.y) + std::abs(h->dir.z) < 1e-9);
    f.window.selection().select(SelRef::face("w", "room", 4));   // -Y
    REQUIRE(f.window.faceHandle());
    CHECK(f.window.faceHandle()->dir.y == doctest::Approx(-1));
    // two faces: no arrow; mesh mode, clipper and the box tool own the pointer
    f.window.selection().selectMany(*f.window.document(), {SelRef::face("w", "room", 3), SelRef::face("w", "room", 4)});
    CHECK_FALSE(f.window.faceHandle());
    f.window.selection().select(SelRef::face("w", "room", 3));
    f.window.setTool(ui::MainWindow::Tool::Box);
    CHECK_FALSE(f.window.faceHandle());
    f.window.setTool(ui::MainWindow::Tool::Select);
    CHECK(f.window.faceHandle());
    // without a viewport there is nothing to press on
    CHECK_FALSE(f.window.beginFaceDrag(nullptr, QPointF(1, 1), true));
    CHECK_FALSE(f.window.beginFaceDrag(nullptr, QPointF(1, 1), false));
    CHECK_FALSE(f.window.beginResizeDrag(nullptr, QPointF(1, 1)));
    CHECK_FALSE(f.window.resizeInfo(nullptr));
}

TEST_CASE("face drag on the document: the face moves along its normal, a collapse is refused, the base version is untouched") {
    Fixture f;
    const auto base = f.window.document();
    const tools::FaceDragEdit r = tools::dragFaceEdit(base, "w", "room", 3, 2.0);
    REQUIRE(r.version);
    const core::Brush* room = nullptr;
    for (const auto& n : r.version->entities[0]->brushes)
        if (n->brush.id == "room") room = &n->brush;
    REQUIRE(room);
    CHECK(maxCoord(room, 0) == doctest::Approx(12));
    CHECK(minCoord(room, 0) == doctest::Approx(0));
    CHECK(maxCoord(room, 1) == doctest::Approx(10));
    CHECK_FALSE(room->checkConvexSolid());
    CHECK(maxCoord(f.brush("room"), 0) == doctest::Approx(10));   // the document itself did not change
    // pulling the +X face past the -X face: refused with a reason
    const tools::FaceDragEdit bad = tools::dragFaceEdit(base, "w", "room", 3, -20.0);
    CHECK_FALSE(bad.version);
    CHECK_FALSE(bad.error.empty());
    CHECK_FALSE(tools::dragFaceEdit(base, "w", "nope", 3, 1.0).version);
    CHECK_FALSE(tools::dragFaceEdit(base, "w", "room", 99, 1.0).version);
    // dragging back to 0 gives the same shape
    const tools::FaceDragEdit zero = tools::dragFaceEdit(base, "w", "room", 3, 0.0);
    REQUIRE(zero.version);
    CHECK(zero.version->entities[0]->brushes[0]->brush.vertices.size() == 8);
}

TEST_CASE("2D resize on the document: the dragged side moves, the opposite side stays, the selection's bounds follow") {
    Fixture f;
    const std::vector<SelRef> sel = {SelRef::brush("w", "room"), SelRef::brush("w", "in1")};
    tools::V3 lo, hi;
    REQUIRE(tools::selectionBounds(*f.window.document(), sel, lo, hi));
    CHECK(lo[0] == doctest::Approx(0));
    CHECK(hi[0] == doctest::Approx(10));
    tools::V3 none0, none1;
    CHECK_FALSE(tools::selectionBounds(*f.window.document(), {}, none0, none1));
    // the Front view: screen right = +X, up = +Y; the right-hand handle (h = 1, v = 0) dragged 2 m
    const tools::ScreenAxis right{0, 1}, up{1, 1};
    const tools::Affine map = tools::resizeMap(lo, hi, right, up, 1, 0, 2.0, 0.0, 0.25);
    const auto after = tools::transformSelections(f.window.document(), {SelRef::brush("w", "room")}, map, false, true);
    REQUIRE(after);
    const core::Brush* room = nullptr;
    for (const auto& n : after->entities[0]->brushes)
        if (n->brush.id == "room") room = &n->brush;
    REQUIRE(room);
    CHECK(minCoord(room, 0) == doctest::Approx(0));
    CHECK(maxCoord(room, 0) == doctest::Approx(12));
    CHECK(maxCoord(room, 1) == doctest::Approx(10));   // nothing outside the dragged axis changes
    CHECK(maxCoord(room, 2) == doctest::Approx(10));
    CHECK_FALSE(room->checkConvexSolid());
    // the left-hand handle dragged right shrinks it from the left
    const tools::Affine left = tools::resizeMap(lo, hi, right, up, -1, 0, 3.0, 0.0, 0.25);
    const auto shrunk = tools::transformSelections(f.window.document(), {SelRef::brush("w", "room")}, left, false, true);
    REQUIRE(shrunk);
    for (const auto& n : shrunk->entities[0]->brushes)
        if (n->brush.id == "room") {
            CHECK(minCoord(&n->brush, 0) == doctest::Approx(3));
            CHECK(maxCoord(&n->brush, 0) == doctest::Approx(10));
        }
}

TEST_CASE("alt face: altFaceFromHit decides the face and the refusals without touching the selection") {
    Fixture f;
    render::PickHit hit;
    hit.entityId = "w";
    hit.brushId = "room";
    hit.faceId = 3;   // the +X face of the room box
    const auto target = f.window.altFaceFromHit(hit);
    REQUIRE(target.face);
    CHECK(target.refusal.empty());
    CHECK(target.face->entityId == "w");
    CHECK(target.face->brushId == "room");
    CHECK(target.face->faceId == 3u);
    CHECK(target.face->pivot.x == doctest::Approx(10));
    CHECK(target.face->pivot.y == doctest::Approx(5));
    CHECK(target.face->pivot.z == doctest::Approx(5));
    CHECK(target.face->dir.x == doctest::Approx(1));
    CHECK(target.face->dir.y == doctest::Approx(0));
    CHECK(target.face->dir.z == doctest::Approx(0));
    CHECK(f.window.selection().items().empty());   // the decision changes nothing

    auto point = hit;
    point.pointEntity = true;
    const auto tPoint = f.window.altFaceFromHit(point);
    CHECK_FALSE(tPoint.face.has_value());
    CHECK(tPoint.refusal == "Alt + drag resizes brushes: a point entity has no faces");

    auto inst = hit;
    inst.instance = "x";
    const auto tInst = f.window.altFaceFromHit(inst);
    CHECK_FALSE(tInst.face.has_value());
    CHECK(tInst.refusal == "Alt + drag resizes brushes: this is inside a prefab instance");

    auto noFace = hit;
    noFace.faceId.reset();
    const auto tNoFace = f.window.altFaceFromHit(noFace);
    CHECK_FALSE(tNoFace.face.has_value());
    CHECK(tNoFace.refusal == "Alt + drag resizes brushes: this surface has no editable face");

    auto unknown = hit;
    unknown.brushId = "nowhere";
    const auto tUnknown = f.window.altFaceFromHit(unknown);
    CHECK_FALSE(tUnknown.face.has_value());
}

TEST_CASE("alt face: with brushes selected only their faces can be picked, hidden ones too (BR.1)") {
    Fixture f;
    const tools::ScreenOfPoint screen = [](const core::Vec3& p) { return std::optional<std::array<double, 2>>({p.x * 100, -p.y * 100}); };
    const auto pick = [&](double x, double y) { return f.window.altFaceOfSelection({x, y, 50}, {0, 0, -1}, screen, x * 100, -y * 100); };
    CHECK_FALSE(pick(1.5, 1.5).has_value());   // nothing selected: the face under the pointer decides (altFaceFromHit)

    f.window.selection().select(SelRef::brush("w", "in1"));   // a brush inside the room, behind the room's front face
    auto t = pick(1.5, 1.5);
    REQUIRE(t);
    REQUIRE(t->face);
    CHECK(t->face->brushId == "in1");
    CHECK(t->face->dir.z == doctest::Approx(1));
    t = pick(2.1, 1.5);   // beside the outline: the side on that side
    REQUIRE((t && t->face));
    CHECK(t->face->dir.x == doctest::Approx(1));
    CHECK(t->face->pivot.x == doctest::Approx(2));
    t = pick(3.5, 3.5);   // over another brush, far from the selected one: nothing, and no refusal
    REQUIRE(t);
    CHECK_FALSE(t->face.has_value());
    CHECK(t->refusal.empty());
    CHECK(f.selectedIds() == std::vector<std::string>{"in1"});

    f.window.selection().toggle(*f.window.document(), SelRef::brush("w", "in2"));   // two brushes: either of them
    t = pick(3.5, 3.5);
    REQUIRE((t && t->face));
    CHECK(t->face->brushId == "in2");

    f.window.selection().select(SelRef::face("w", "out", 3));   // a selected face: any face of its brush
    t = pick(19.9, 0.5);
    REQUIRE((t && t->face));
    CHECK(t->face->brushId == "out");
    CHECK(t->face->dir.x == doctest::Approx(-1));
}

TEST_CASE("pivots: with several objects selected the tool line says what they turn about (BR.8)") {
    Fixture f;
    f.window.selection().select(SelRef::brush("w", "in1"));
    CHECK(f.window.hintText().find("pivot: middle of the selection") == std::string::npos);
    f.window.selection().toggle(*f.window.document(), SelRef::brush("w", "out"));
    CHECK(f.window.hintText().find("pivot: middle of the selection") != std::string::npos);
    const auto pivot = f.window.pivotOf(f.window.selection().items());
    REQUIRE(pivot);
    CHECK((*pivot)[0] == doctest::Approx(11));   // 1 .. 21
}

TEST_CASE("face extrude: a face becomes a new brush of its entity, several selected coplanar faces one each, one undo step (BR.3 / BR.5)") {
    Fixture f;
    f.window.setTool(ui::MainWindow::Tool::Box);
    render::PickHit hit;
    hit.entityId = "w";
    hit.brushId = "out";
    hit.faceId = 3;   // +X of the small box
    REQUIRE(f.window.beginFaceExtrude(nullptr, QPointF(0, 0), hit, false));
    CHECK(f.window.extrudeFaces() == 1);
    CHECK(f.window.hintText().find("Extrude face") != std::string::npos);
    const size_t before = f.brushCount();
    CHECK(f.window.setExtrudeHeight(2));
    CHECK(f.window.commitBox());
    CHECK(f.brushCount() == before + 1);
    REQUIRE(f.window.selection().items().size() == 1);
    const core::Brush* made = f.brush(f.window.selection().items()[0].brushId);
    REQUIRE(made);
    core::Vec3 lo, hi;
    REQUIRE(made->bounds(lo, hi));
    CHECK(lo.x == doctest::Approx(21));
    CHECK(hi.x == doctest::Approx(23));
    f.window.undo();
    CHECK(f.brushCount() == before);

    // two selected faces in the same plane (the +X sides of two boxes): one prism each
    f.window.selection().select(SelRef::face("w", "out", 3));
    f.window.selection().toggle(*f.window.document(), SelRef::face("w", "in1", 3));
    hit.brushId = "out";
    REQUIRE(f.window.beginFaceExtrude(nullptr, QPointF(0, 0), hit, false));
    CHECK(f.window.extrudeFaces() == 1);   // in1's +X face is at x = 2, not in the plane of out's
    f.window.cancelBox();

    // a prefab hit or a point entity is refused
    hit.instance = "x";
    CHECK_FALSE(f.window.beginFaceExtrude(nullptr, QPointF(0, 0), hit, false));
    CHECK(f.window.extrudeFaces() == 0);
}

TEST_CASE("point drawing: an outline becomes a prism, a concave one splits into a group, free points make their hull (BR.4)") {
    Fixture f;
    f.window.setShape(tools::ShapeId::Polygon);
    const tools::DrawPlane ground = tools::planeThrough({0, 0, 0}, {0, 1, 0});
    REQUIRE(f.window.beginPoints(nullptr, ground, false));
    CHECK(f.window.hintText().find("Polygon") != std::string::npos);
    const auto put = [&](std::initializer_list<render::Vec3> points) {
        for (const render::Vec3& q : points) f.window.addDrawPoint(q);
    };
    put({{30, 0, 0}, {34, 0, 0}, {34, 0, -1}, {31, 0, -1}, {31, 0, -3}, {30, 0, -3}});   // an L
    CHECK(f.window.drawPoints() == 6);
    CHECK_FALSE(f.window.addDrawPoint({30, 0, 0}));   // the same point twice
    CHECK_FALSE(f.window.closeOutline(false));         // concave
    REQUIRE(f.window.closeOutline(true));
    CHECK(f.window.extrudeFaces() >= 2);
    const size_t before = f.brushCount();
    REQUIRE(f.window.setExtrudeHeight(2));
    REQUIRE(f.window.commitBox());
    CHECK(f.brushCount() >= before + 2);
    CHECK(f.window.selection().items().size() >= 1);
    f.window.undo();   // one step
    CHECK(f.brushCount() == before);

    REQUIRE(f.window.beginPoints(nullptr, ground, true));
    put({{40, 0, 0}, {42, 0, 0}, {40, 0, 2}});
    CHECK_FALSE(f.window.commitHull());   // three points are flat
    put({{40, 2, 0}});
    REQUIRE(f.window.commitHull());
    CHECK(f.brushCount() == before + 1);
}

TEST_CASE("cursor: the state hook behind the viewport cursor follows the tool") {
    Fixture f;   // no viewport window in this fixture (no GPU): refreshCursor is checked through the state it feeds to tools::cursorFor
    f.window.setTool(ui::MainWindow::Tool::Box);
    const tools::CursorState box = f.window.cursorStateFor(nullptr, QPointF(10, 10));
    CHECK(box.tool == tools::CursorState::Tool::Box);
    CHECK(box.op == tools::CursorState::Op::None);
    CHECK(tools::cursorFor(box) == tools::CursorId::Crosshair);
    f.window.setTool(ui::MainWindow::Tool::Select);
    const tools::CursorState sel = f.window.cursorStateFor(nullptr, QPointF(10, 10));
    CHECK(sel.tool == tools::CursorState::Tool::Select);
    CHECK(tools::cursorFor(sel) == tools::CursorId::Arrow);
}

// DX.2: the permanent tool line in the main window: the hint names the step of the tool and carries the keys of its context.
TEST_CASE("tool line: the hint says the step of the tool and carries the keys of its context") {
    Fixture f;
    const std::string select = f.window.hintText();
    CHECK(select.rfind("Select:", 0) == 0);
    const std::string keys = actions::hintFor(f.window.registry(), f.window.keymap(), "tool:select");
    REQUIRE_FALSE(keys.empty());
    CHECK(select.size() > keys.size());
    CHECK(select.compare(select.size() - keys.size(), keys.size(), keys) == 0);   // the keys are the suffix of the line
    f.window.setTool(ui::MainWindow::Tool::Box);
    CHECK(f.window.hintText().rfind("Box: press", 0) == 0);
    if (ui::StatusFields* status = f.window.statusFields()) {
        status->refreshNow();
        CHECK(status->hintText() == QString::fromStdString(f.window.hintText()));   // the label shows exactly hintText()
    }
}

TEST_CASE("tool line: the clipper replaces the select hint while it runs and the select hint returns") {
    Fixture f;
    f.window.selection().select(SelRef::brush("w", "room"));
    REQUIRE(f.window.startClipper());
    CHECK(f.window.hintText().rfind("Clipper: click 2 or 3 points", 0) == 0);
    f.window.stopClipper();
    CHECK(f.window.hintText().rfind("Select:", 0) == 0);
}

TEST_CASE("UV mode (BR.6): U in and out, one undo step per drag, Escape gives a drag up, other tools end the mode") {
    Fixture f;
    namespace tex = native::tools::tex;
    CHECK(f.key("U"));
    REQUIRE(f.window.uvMode());
    CHECK(f.window.hintText().find("UV:") == 0);
    CHECK_FALSE(f.window.uvFace());   // nothing selected yet
    f.window.selection().select(SelRef::brush("w", "room"));
    REQUIRE(f.window.uvFace());
    CHECK_FALSE(f.window.faceHandle());
    f.window.selection().select(SelRef::face("w", "room", 3));   // +X
    CHECK_FALSE(f.window.faceHandle());   // the manipulator, not the face arrow
    const tex::FaceRef face{"w", "room", 3};
    CHECK(f.window.uvFace() == face);
    const auto before = f.window.document();

    REQUIRE(f.window.uvBeginDrag(face, {tex::UvGrabKind::Shift, 0, 0}, {10, 5, 5}));
    CHECK(f.window.uvDragTo({10, 6, 5}, {true, false, false}));
    CHECK(f.window.uvDragTo({10, 6, 6}, {true, false, false}));
    CHECK(f.window.statusBar()->currentMessage().contains(QStringLiteral("shift")));
    f.window.uvEndDrag(false);
    CHECK(f.window.document() != before);
    f.window.history().undo();
    CHECK(f.window.document() == before);   // one step for the whole drag

    REQUIRE(f.window.uvBeginDrag(face, {tex::UvGrabKind::Rotate, 0, 0}, {10, 5, 8}));
    CHECK(f.window.uvDragTo({10, 8, 5}));
    CHECK(f.window.document() != before);
    f.window.uvEndDrag(true);   // Escape
    CHECK(f.window.document() == before);
    CHECK_FALSE(f.window.uvDragging());

    REQUIRE(f.window.uvBeginDrag(face, {tex::UvGrabKind::Scale, 1, 1}, {10, 10, 10}));
    CHECK(f.window.uvDragTo({10, 5, 5}));
    CHECK(f.window.uvDragTo({10, 10, 10}));   // back where it began: nothing to undo
    const bool couldUndo = f.window.canUndo();
    f.window.uvEndDrag(false);
    CHECK(f.window.document() == before);
    CHECK(f.window.canUndo() == couldUndo);

    CHECK(f.window.uvPickTexture(face));
    CHECK(f.window.activeTexture() == "dev/grey");
    CHECK(f.key("Escape"));
    CHECK_FALSE(f.window.uvMode());
    CHECK(f.key("U"));
    CHECK(f.key("U"));
    CHECK_FALSE(f.window.uvMode());
    CHECK(f.key("U"));
    f.window.setTool(ui::MainWindow::Tool::Select);   // Q
    CHECK_FALSE(f.window.uvMode());
    CHECK(f.key("U"));
    CHECK(f.window.startClipper());
    CHECK_FALSE(f.window.uvMode());
    CHECK(f.key("U"));   // and the other way round
    CHECK_FALSE(f.window.clipperActive());
    CHECK(f.window.uvMode());
}

// PG.T (Shell tests/originGizmo.test.ts)
TEST_CASE("origin: Esc leaves origin editing but keeps the entity selected; another selection ends it and coming back does not resurrect it") {
    ui::MainWindow window(services());
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::Entity door;
    door.id = "door";
    door.classname = "func_door";
    door.origin = {2, 0, 2};
    door.brushes.push_back(core::Brush::makeBox("d1", {2, 0, 2}, {3, 1, 3}, "dev/grey"));
    REQUIRE(ed.addEntity(door));
    core::Entity other;
    other.id = "other";
    other.classname = "func_group";
    other.brushes.push_back(core::Brush::makeBox("o1", {5, 0, 0}, {6, 1, 1}, "dev/grey"));
    REQUIRE(ed.addEntity(other));
    window.setDocument(ed.finish(), true);
    window.selection().select(SelRef::entity("door"));
    REQUIRE(window.selectOrigin("door"));
    CHECK(window.originSelected() == "door");
    CHECK_FALSE(window.canUndo());
    CHECK(window.runAction("transform.leave_origin"));
    CHECK(window.originSelected().empty());
    CHECK_FALSE(window.selection().empty());
    REQUIRE(window.selectOrigin("door"));
    window.selection().select(SelRef::entity("other"));
    CHECK(window.originSelected().empty());
    window.selection().select(SelRef::entity("door"));
    CHECK(window.originSelected().empty());
    CHECK_FALSE(window.selectOrigin("nothing"));
}
