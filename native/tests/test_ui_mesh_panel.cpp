// DX.19b (Qt side): the Mesh operations panel: the pure model (meshOps over the window's own registry and keymap), the key chip after a rebinding, the
// enabled states and the hint outside / inside mesh mode with the dock opening on the mode, and running an operation from a button as one undo step.
// Offscreen platform, the window is never shown.
#include <doctest.h>

#include <DockWidget.h>

#include <QCoreApplication>
#include <QLabel>
#include <QPushButton>
#include <QStatusBar>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "ui/app_actions.h"
#include "ui/main_window.h"
#include "ui/mesh_panel.h"
#include "ui/mesh_panel_model.h"

using namespace native;
using doc::SelRef;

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
    void selectBrush() { window.selection().select(SelRef::brush("w", "b")); }
    bool enter() {
        selectBrush();
        return window.enterMeshMode();
    }
};

const ui::MeshOp* findOp(const std::vector<ui::MeshOp>& ops, const std::string& action) {
    const auto it = std::find_if(ops.begin(), ops.end(), [&](const ui::MeshOp& o) { return o.action == action; });
    return it == ops.end() ? nullptr : &*it;
}

std::vector<const ui::MeshOp*> opsOf(const std::vector<ui::MeshOp>& ops, const std::string& action) {
    std::vector<const ui::MeshOp*> out;
    for (const ui::MeshOp& o : ops)
        if (o.action == action) out.push_back(&o);
    return out;
}

QPushButton* opButton(ui::MeshPanel* panel, const std::string& name) {
    QWidget* w = panel->part(QString::fromStdString(name));
    REQUIRE_MESSAGE(w != nullptr, "no part ", name);
    auto* b = qobject_cast<QPushButton*>(w);
    REQUIRE_MESSAGE(b != nullptr, "part ", name, " is not a button");
    return b;
}

QLabel* chip(ui::MeshPanel* panel, const std::string& name) {
    QWidget* w = panel->part(QString::fromStdString(name));
    REQUIRE_MESSAGE(w != nullptr, "no part ", name);
    auto* l = qobject_cast<QLabel*>(w);
    REQUIRE_MESSAGE(l != nullptr, "part ", name, " is not a label");
    return l;
}

std::vector<QPushButton*> allOpButtons(ui::MeshPanel* panel) {
    std::vector<QPushButton*> out;
    for (QPushButton* b : panel->findChildren<QPushButton*>())
        if (b->objectName().startsWith(QStringLiteral("op:"))) out.push_back(b);
    return out;
}

} // namespace

TEST_CASE("mesh panel: the model lists every mesh operation with its keys and its group") {
    Fixture f;
    const std::vector<ui::MeshOp> ops = ui::meshOps(f.window.registry(), f.window.keymap());

    const ui::MeshOp* extrude = findOp(ops, "mesh.extrude");
    REQUIRE(extrude);
    CHECK(extrude->keys == "E");
    CHECK(extrude->label == "Extrude");
    const ui::MeshOp* bevel = findOp(ops, "mesh.bevel");
    REQUIRE(bevel);
    CHECK(bevel->keys == "Ctrl+B");

    const auto elements = opsOf(ops, "mesh.element");
    REQUIRE(elements.size() == 3);
    CHECK(elements[0]->label == "Vertices");
    CHECK(elements[1]->label == "Edges");
    CHECK(elements[2]->label == "Faces");
    CHECK(elements[0]->keys == "1");
    CHECK(elements[1]->keys == "2");
    CHECK(elements[2]->keys == "3");

    const auto subdivides = opsOf(ops, "mesh.subdivide");
    REQUIRE(subdivides.size() == 3);
    for (const ui::MeshOp* s : subdivides) CHECK(s->label.find('&') == std::string::npos);

    const auto mirrors = opsOf(ops, "mesh.mirror");
    REQUIRE(mirrors.size() == 3);
    CHECK(mirrors[0]->label == "Mirror X");
    CHECK(mirrors[1]->label == "Mirror Y");
    CHECK(mirrors[2]->label == "Mirror Z");

    for (const char* id : {"mesh.toggle", "mesh.pick", "mesh.knife_finish", "mesh.knife_cancel"})
        CHECK(findOp(ops, id) == nullptr);

    // every mode:mesh action of the registry (other than the excluded ones) is listed
    for (const actions::ActionDef& d : f.window.registry().all()) {
        if (d.id.rfind("mesh.", 0) != 0) continue;
        if (d.id == "mesh.toggle" || d.id == "mesh.pick" || d.id == "mesh.knife_finish" || d.id == "mesh.knife_cancel") continue;
        const bool meshContext = std::find(d.contexts.begin(), d.contexts.end(), "mode:mesh") != d.contexts.end();
        CHECK_MESSAGE(meshContext, "no mode:mesh context on ", d.id);
        CHECK_MESSAGE(findOp(ops, d.id) != nullptr, "missing op for ", d.id);
    }

    // the groups come in the stated order
    std::vector<std::string> order;
    for (const ui::MeshOp& o : ops)
        if (order.empty() || order.back() != o.group) order.push_back(o.group);
    const std::vector<std::string> expected = {"Select", "Add geometry", "Cut", "Clean up", "Normals", "Other"};
    std::vector<std::string> wanted;
    for (const std::string& g : expected)
        if (std::find(order.begin(), order.end(), g) != order.end()) wanted.push_back(g);
    CHECK(order == wanted);
}

TEST_CASE("mesh panel: a rebinding shows up in the key chip after a refresh") {
    Fixture f;
    ui::MeshPanel* panel = f.window.meshPanel();
    REQUIRE(panel);
    panel->refreshNow();
    CHECK(chip(panel, "keys:mesh.extrude")->text() == QStringLiteral("E"));

    actions::Binding old;
    REQUIRE(actions::makeBinding("mesh.extrude", "mode:mesh", "E", nullptr, false, old));
    REQUIRE(f.window.keymap().unbindUser(old));
    actions::Binding shifted;
    std::string err;
    REQUIRE_MESSAGE(actions::makeBinding("mesh.extrude", "mode:mesh", "Shift+E", nullptr, false, shifted, &err), err);
    f.window.keymap().bindUser(shifted);
    f.window.keymapEdited();
    panel->refreshNow();
    CHECK(chip(panel, "keys:mesh.extrude")->text() == QStringLiteral("Shift+E"));
}

TEST_CASE("mesh panel: outside mesh mode every button is disabled and the hint shows; mesh mode enables them and opens the dock") {
    Fixture f;
    ui::MeshPanel* panel = f.window.meshPanel();
    REQUIRE(panel);
    panel->refreshNow();
    std::vector<QPushButton*> buttons = allOpButtons(panel);
    REQUIRE_FALSE(buttons.empty());
    for (QPushButton* b : buttons) CHECK_FALSE(b->isEnabled());
    QLabel* hint = qobject_cast<QLabel*>(panel->part(QStringLiteral("hint")));
    REQUIRE(hint);
    CHECK_FALSE(hint->isHidden());

    REQUIRE(f.window.meshDock());
    f.window.meshDock()->toggleView(false);   // closed first: entering mesh mode has to open it again
    CHECK_FALSE(f.window.meshDock()->toggleViewAction()->isChecked());

    REQUIRE(f.enter());
    panel->refreshNow();
    CHECK(opButton(panel, "op:mesh.select_all")->isEnabled());
    CHECK(hint->isHidden());
    CHECK(f.window.meshDock()->toggleViewAction()->isChecked());
}

TEST_CASE("mesh panel: running an operation from a button changes the document and one undo restores it") {
    Fixture f;
    ui::MeshPanel* panel = f.window.meshPanel();
    REQUIRE(panel);
    REQUIRE(f.enter());
    panel->refreshNow();

    opButton(panel, "op:mesh.element:2")->click();   // Faces
    CHECK(f.window.meshElement() == tools::mesh::SelMode::Face);
    opButton(panel, "op:mesh.select_all")->click();
    REQUIRE_FALSE(f.window.meshSelection().faces.empty());

    const std::shared_ptr<const doc::DocumentVersion> before = f.window.document();
    opButton(panel, "op:mesh.flip")->click();
    CHECK(f.window.document() != before);
    f.window.undo();
    CHECK(f.window.document() == before);
}

TEST_CASE("mesh panel: the rows are made by themselves a turn of the event loop after the window is built (no refreshNow, no keymap change)") {
    Fixture f;
    ui::MeshPanel* panel = f.window.meshPanel();
    REQUIRE(panel);
    QCoreApplication::processEvents();
    CHECK(panel->part(QStringLiteral("op:mesh.extrude")) != nullptr);
}
