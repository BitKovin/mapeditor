// DX.19a: mesh mode shows only the element kind you can pick -- the pure display helpers (ui/mesh_display) on a box brush (6 quad faces, 8 vertices, 12 edges)
// and the MainWindow's face fills and hover. Offscreen platform, the window is never shown, no GPU (the box fixture is copied from tests/test_ui_mesh.cpp).
#include <doctest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <QApplication>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "render/line_vertex.h"
#include "ui/app_actions.h"
#include "ui/main_window.h"
#include "ui/mesh_display.h"

using namespace native;
using doc::SelRef;
namespace msh = native::tools::mesh;
namespace mud = native::ui;

namespace {

std::shared_ptr<const doc::DocumentVersion> oneBox() {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::Entity w;
    w.id = "w";
    w.classname = "worldspawn";
    w.brushes.push_back(core::Brush::makeBox("b", {0, 0, 0}, {2, 2, 2}, "dev/grey"));
    REQUIRE(ed.addEntity(w));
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
    Fixture() : window(services()) { window.setDocument(oneBox(), true); }
    const core::Brush& brush() { return window.document()->entities[0]->brushes[0]->brush; }
    void selectBrush() { window.selection().select(SelRef::brush("w", "b")); }
    bool enter() {
        selectBrush();
        return window.enterMeshMode();
    }
};

core::Brush boxBrush() { return core::Brush::makeBox("b", {0, 0, 0}, {2, 2, 2}, "dev/grey"); }

size_t countColor(const std::vector<render::LineVertex>& v, uint32_t rgba) {
    size_t n = 0;
    for (const auto& lv : v)
        if (lv.rgba == rgba) ++n;
    return n;
}

} // namespace

TEST_CASE("mesh display: vertex mode shows the wire and a marker per vertex, picked and hovered ones stand out") {
    const core::Brush b = boxBrush();
    REQUIRE(b.vertices.size() == 8);
    REQUIRE(b.faces.size() == 6);
    const msh::MeshSel none;
    const mud::MeshHover noHover;
    const auto lines = mud::meshEdgeLineList(b, msh::SelMode::Vertex, none, noHover);
    CHECK(lines.size() == 24);   // 12 edges, two vertices each
    CHECK(countColor(lines, mud::kMeshWire) == 24);
    const auto markers = mud::meshMarkers(b, msh::SelMode::Vertex, none, noHover);
    REQUIRE(markers.size() == 8);
    for (const auto& m : markers) {
        CHECK(m.halfPx == 3.0);
        CHECK(m.rgba == mud::kMeshVertex);
    }
    CHECK(mud::meshFaceFills(b, msh::SelMode::Vertex, none, noHover).empty());

    msh::MeshSel picked;
    picked.verts = {3};
    const auto m2 = mud::meshMarkers(b, msh::SelMode::Vertex, picked, noHover);
    REQUIRE(m2.size() == 8);
    CHECK(m2[3].rgba == mud::kMeshPicked);
    CHECK(m2[3].halfPx == 5.0);
    CHECK(m2[4].rgba == mud::kMeshVertex);

    mud::MeshHover hover;
    hover.vertex = 4;
    const auto m3 = mud::meshMarkers(b, msh::SelMode::Vertex, none, hover);
    REQUIRE(m3.size() == 8);
    CHECK(m3[4].rgba == mud::kMeshHover);
    CHECK(m3[4].halfPx == 5.0);
    CHECK(m3[3].rgba == mud::kMeshVertex);
}

TEST_CASE("mesh display: edge mode shows every edge in full, the hovered and the picked ones in their colours, no markers") {
    const core::Brush b = boxBrush();
    const msh::MeshSel none;
    const mud::MeshHover noHover;
    const auto lines = mud::meshEdgeLineList(b, msh::SelMode::Edge, none, noHover);
    CHECK(lines.size() == 24);
    CHECK(countColor(lines, mud::kMeshEdge) == 24);
    CHECK(mud::meshMarkers(b, msh::SelMode::Edge, none, noHover).empty());
    CHECK(mud::meshFaceFills(b, msh::SelMode::Edge, none, noHover).empty());

    mud::MeshHover hover;
    hover.edge = msh::edgeKey(0, 1);
    const auto lit = mud::meshEdgeLineList(b, msh::SelMode::Edge, none, hover);
    CHECK(lit.size() == 24);
    CHECK(countColor(lit, mud::kMeshHover) == 2);
    CHECK(countColor(lit, mud::kMeshEdge) == 22);

    msh::MeshSel picked;
    picked.edges = {msh::edgeKey(0, 1)};
    const auto pk = mud::meshEdgeLineList(b, msh::SelMode::Edge, picked, noHover);
    CHECK(countColor(pk, mud::kMeshPicked) == 2);
    CHECK(countColor(pk, mud::kMeshEdge) == 22);
    const auto both = mud::meshEdgeLineList(b, msh::SelMode::Edge, picked, hover);   // picked wins over the hover
    CHECK(countColor(both, mud::kMeshPicked) == 2);
    CHECK(countColor(both, mud::kMeshHover) == 0);
}

TEST_CASE("mesh display: face mode tints every face, picked and hovered faces stand out, with a centre dot each") {
    const core::Brush b = boxBrush();
    const msh::MeshSel none;
    const mud::MeshHover noHover;
    const auto fills = mud::meshFaceFills(b, msh::SelMode::Face, none, noHover);
    CHECK(fills.size() == 36);   // 6 faces, 2 triangles each, 3 vertices
    CHECK(countColor(fills, mud::kFaceTint) == 36);
    const auto wire = mud::meshEdgeLineList(b, msh::SelMode::Face, none, noHover);
    CHECK(wire.size() == 24);
    CHECK(countColor(wire, mud::kMeshWire) == 24);

    const uint32_t F = b.faces[0].id;
    msh::MeshSel picked;
    picked.faces = {F};
    const auto f2 = mud::meshFaceFills(b, msh::SelMode::Face, picked, noHover);
    CHECK(countColor(f2, mud::kFaceTintPicked) == 6);   // exactly that face's 6 vertices
    CHECK(countColor(f2, mud::kFaceTint) == 30);
    const auto e2 = mud::meshEdgeLineList(b, msh::SelMode::Face, picked, noHover);
    CHECK(countColor(e2, mud::kMeshPicked) == 8);   // the 4 edges of the face
    CHECK(countColor(e2, mud::kMeshWire) == 16);

    mud::MeshHover hover;
    hover.face = b.faces[1].id;
    const auto f3 = mud::meshFaceFills(b, msh::SelMode::Face, none, hover);
    CHECK(countColor(f3, mud::kFaceTintHover) == 6);
    CHECK(countColor(f3, mud::kFaceTint) == 30);

    const auto markers = mud::meshMarkers(b, msh::SelMode::Face, none, noHover);
    REQUIRE(markers.size() == 6);
    const core::BrushFace& f0 = b.faces[0];   // one centre against the mean of its loop
    core::Vec3 mean{0, 0, 0};
    for (uint32_t vi : f0.loop) {
        mean.x += b.vertices[vi].x;
        mean.y += b.vertices[vi].y;
        mean.z += b.vertices[vi].z;
    }
    mean.x /= static_cast<double>(f0.loop.size());
    mean.y /= static_cast<double>(f0.loop.size());
    mean.z /= static_cast<double>(f0.loop.size());
    bool found = false;
    for (const auto& m : markers)
        if (std::fabs(m.at.x - mean.x) < 1e-9 && std::fabs(m.at.y - mean.y) < 1e-9 && std::fabs(m.at.z - mean.z) < 1e-9) found = true;
    CHECK(found);
}

TEST_CASE("mesh display: the main window shows the face fills only in face mode and the hover starts empty") {
    Fixture f;
    CHECK(f.window.meshFaceFills().empty());   // not in mesh mode
    REQUIRE(f.enter());
    CHECK(f.window.meshElement() == msh::SelMode::Vertex);
    CHECK(f.window.meshFaceFills().empty());
    CHECK(f.window.meshHover() == mud::MeshHover{});
    CHECK(f.window.runAction("mesh.element", {{"element", "face"}}));
    CHECK(f.window.meshFaceFills().size() == 36);
    CHECK(f.window.runAction("mesh.toggle"));
    CHECK_FALSE(f.window.meshMode());
    CHECK(f.window.meshFaceFills().empty());
}
