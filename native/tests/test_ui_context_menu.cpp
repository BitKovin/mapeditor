// T11.10c: the right-click menus: the entries (pure), the registry actions they name, the selection that follows the click, and telling a click from a camera drag.
#include <doctest.h>

#include <QAction>
#include <QMenu>
#include <QTemporaryDir>

#include <filesystem>
#include <fstream>

#include "doc/edit.h"
#include "doc/io.h"
#include "render/picking.h"
#include "tools/context_menu.h"
#include "ui/app_actions.h"
#include "ui/main_window.h"

using namespace native;

namespace {

ui::Services services() {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    return sv;
}

std::shared_ptr<const doc::DocumentVersion> oneBox() {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::Entity w;
    w.id = "w";
    w.classname = "worldspawn";
    w.brushes.push_back(core::Brush::makeBox("a", {0, 0, 0}, {4, 2, 3}, "dev/grey"));
    w.brushes.push_back(core::Brush::makeBox("b", {10, 0, 0}, {12, 2, 3}, "dev/grey"));
    REQUIRE(ed.addEntity(w));
    const auto v = ed.finish();
    REQUIRE(v);
    return v;
}

render::PickHit hitOn(const std::string& brush, uint32_t face) {
    render::PickHit h;
    h.entityId = "w";
    h.brushId = brush;
    h.faceId = face;
    return h;
}

QAction* find(QMenu& menu, const QString& action, const QString& text = {}) {
    for (QAction* a : menu.actions()) {
        if (a->menu())
            if (QAction* inner = find(*a->menu(), action, text)) return inner;
        if (a->objectName() == action && (text.isEmpty() || a->text() == text)) return a;
    }
    return nullptr;
}

size_t brushCount(ui::MainWindow& w, const std::string& entity) {
    return w.document()->entities[static_cast<size_t>(w.document()->findEntity(entity))]->brushes.size();
}

} // namespace

TEST_CASE("context menu: the object menu lists the Shell's entries, each naming a registry action") {
    const auto entries = tools::objectContextMenu({"func_door", "func_button", "func_door"}, 3);
    REQUIRE(entries.size() >= 20);
    CHECK(entries[0].label == "Make entity");
    REQUIRE(entries[0].sub.size() == 2);   // sorted, no duplicates
    CHECK(entries[0].sub[0].params["classname"] == "func_button");
    CHECK(entries[0].sub[0].action == "edit.make_entity");
    bool unhide = false, separators = false;
    for (const tools::MenuEntry& e : entries) {
        if (e.action == "edit.unhide_all") unhide = e.label == "Unhide all (3)";
        if (e.separator) separators = true;
    }
    CHECK(unhide);
    CHECK(separators);
    CHECK(tools::makeEntityClasses({}).size() == 4);   // without a definition list
    CHECK(tools::meshContextMenu().size() == 8);
    const auto face = tools::surfaceContextMenu("w", "a", 3);
    REQUIRE(face.size() == 2);
    CHECK(face[1].action == "context.flow_surface");
    CHECK(face[1].params["faceId"] == 3);
}

TEST_CASE("context menu: every action a menu names exists in the registry") {
    ui::MainWindow window(services());
    std::vector<tools::MenuEntry> all = tools::objectContextMenu({}, 0);
    for (const auto& e : tools::meshContextMenu()) all.push_back(e);
    for (const auto& e : tools::surfaceContextMenu("w", "a", 0)) all.push_back(e);
    for (const auto& e : tools::coplanarContextMenu("w", "a", 0)) all.push_back(e);
    for (size_t i = 0; i < all.size(); ++i) {
        if (!all[i].sub.empty()) all.insert(all.end(), all[i].sub.begin(), all[i].sub.end());
        if (all[i].separator || !all[i].sub.empty()) continue;
        INFO("action " << all[i].action);
        CHECK(window.registry().find(all[i].action) != nullptr);
    }
}

TEST_CASE("context menu: a right-click selects what is under it and the entries follow the selection") {
    ui::MainWindow window(services());
    window.setDocument(oneBox(), true);
    // nothing selected, nothing hit: only what needs no selection is enabled
    auto empty = window.contextMenuOf(window.contextEntries(std::nullopt), nullptr);
    CHECK_FALSE(find(*empty, "edit.delete")->isEnabled());
    CHECK_FALSE(find(*empty, "edit.unhide_all")->isEnabled());
    CHECK(find(*empty, "edit.paste")->isEnabled());
    // a hit on brush "a" selects it
    const auto entries = window.contextEntries(hitOn("a", 0));
    REQUIRE(window.selection().items().size() == 1);
    CHECK(window.selection().items()[0].brushId == "a");
    auto menu = window.contextMenuOf(entries, nullptr);
    CHECK(find(*menu, "edit.delete")->isEnabled());
    CHECK(find(*menu, "edit.make_entity", "func_detail")->isEnabled());
    // a hit on a brush that is part of the selection leaves the selection alone
    window.selection().selectMany(*window.document(), {doc::SelRef::brush("w", "a"), doc::SelRef::brush("w", "b")});
    (void)window.contextEntries(hitOn("a", 1));
    CHECK(window.selection().items().size() == 2);
}

TEST_CASE("context menu: Make entity and Delete run through the registry as one undo step each") {
    ui::MainWindow window(services());
    window.setDocument(oneBox(), true);
    auto menu = window.contextMenuOf(window.contextEntries(hitOn("a", 0)), nullptr);
    find(*menu, "edit.make_entity", "func_detail")->trigger();
    REQUIRE(window.document()->findEntity("w") >= 0);
    CHECK(brushCount(window, "w") == 1);   // brush "a" left the world
    CHECK(window.document()->entities.size() == 2);
    window.undo();
    CHECK(window.document()->entities.size() == 1);
    CHECK(brushCount(window, "w") == 2);
    auto again = window.contextMenuOf(window.contextEntries(hitOn("b", 0)), nullptr);
    find(*again, "edit.delete")->trigger();
    CHECK(brushCount(window, "w") == 1);
}

TEST_CASE("context menu: with a face selected, another face offers the surface menu") {
    ui::MainWindow window(services());
    window.setDocument(oneBox(), true);
    window.selection().select(hitOn("a", 0).toSelRef(true));
    REQUIRE(window.selectedFaceRef().has_value());
    const auto entries = window.contextEntries(hitOn("b", 2));
    REQUIRE(entries.size() == 4);   // copy, flow, and the two "Select coplanar faces" (PG.3)
    CHECK(entries[2].action == "edit.select_coplanar");
    CHECK(entries[3].params["scope"] == "map");
    CHECK(entries[0].action == "context.copy_surface");
    CHECK(entries[0].params["brushId"] == "b");
    CHECK(entries[0].params["faceId"] == 2);
    CHECK(window.selectedFaceRef().has_value());   // the selection stays so the paste can be repeated
    // the same face again is an ordinary right-click on it
    const auto same = window.contextEntries(hitOn("a", 0));
    CHECK(same.size() > 2);
}

TEST_CASE("context menu: a click is told from a drag by the pointer travel") {
    ui::MainWindow window(services());
    window.contextClickBegin(QPointF(40, 50));
    window.contextClickMove(1, -2);
    CHECK(window.contextClickEnd());
    CHECK(window.contextClickAt() == QPointF(40, 50));
    window.contextClickMove(3, 0);
    CHECK_FALSE(window.contextClickEnd());
    window.contextClickBegin(QPointF(1, 1));   // the next press starts over
    CHECK(window.contextClickEnd());
}

TEST_CASE("lift material: Shift + right-click is bound to an action that needs a viewport and a face") {
    ui::MainWindow window(services());
    REQUIRE(window.registry().find("texture.lift_at") != nullptr);
    bool bound = false;
    for (const auto& b : window.keymap().effective()) bound = bound || (b.action == "texture.lift_at" && b.input == "Shift+RMB" && b.context == "area:viewport");
    CHECK(bound);
    window.setDocument(oneBox(), true);
    CHECK_FALSE(window.liftMaterialAt(nullptr, QPointF(10, 10)));   // no viewport: nothing happens, nothing lifted
    CHECK(window.activeTexture() == "dev/grey");
}

// ---- DX.13: "Add entity" in the right-click menu --------------------------------------------------------------------------------

namespace {

// The game's classes of these tests: three lights, two doors, a logic class, a player start and one class without an underscore.
const char* kAddEnt = R"(<classes>
<point name="light_point" color="1 1 0" box="-8 -8 -8 8 8 8">
A point light.
It shines in every direction.
</point>
<point name="light_spot" color="1 1 0" box="-8 -8 -8 8 8 8">A spot light.</point>
<point name="light_sky" color="1 1 0">The sky seen through a window.</point>
<group name="func_door" color="0 0.4 0.7">A door.</group>
<group name="func_door_rotating" color="0 0.4 0.7">A rotating door.</group>
<group name="logic_graph" color="0.5 0.5 0.5">Logic.</group>
<point name="info_player_start" color="0 1 0" box="-16 -16 -24 16 16 32">The player start.</point>
<point name="transformPoint" color="1 0 0">A transform point.</point>
</classes>
)";

// A window with those definitions: the offscreen tests have no render thread, so setupScene does not read them (loadEntityDefinitions does).
struct WithDefs {
    QTemporaryDir dir;
    ui::MainWindow window;
    WithDefs() : window(services()) {
        REQUIRE(dir.isValid());
        const std::string root = dir.path().toStdString();
        {
            std::ofstream out(root + "/entities.ent", std::ios::binary);
            REQUIRE(out.good());
            out << kAddEnt;
        }
        window.setAssetsRoot(root);
        window.loadEntityDefinitions();
        REQUIRE(window.entityDefinitions());
        window.setDocument(oneBox(), true);
    }
};

// The entity of `classname` (the worldspawn is skipped), null when there is none.
const doc::EntityNode* entityOfClass(ui::MainWindow& w, const std::string& classname) {
    for (const auto& e : w.document()->entities)
        if (e->typed.classname == classname) return e.get();
    return nullptr;
}

// Every leaf of a menu tree, in order.
void leaves(const std::vector<tools::MenuEntry>& entries, std::vector<const tools::MenuEntry*>& out) {
    for (const tools::MenuEntry& e : entries) {
        if (e.separator) continue;
        if (!e.sub.empty()) leaves(e.sub, out);
        else out.push_back(&e);
    }
}

} // namespace

TEST_CASE("add entity: the classes are grouped by the text before their first underscore, the recent ones first") {
    const std::vector<std::string> classes = {"light_point", "light_spot", "light_sky", "func_door", "func_door_rotating", "logic_graph", "info_player_start", "transformPoint"};
    const auto menu = tools::addEntityMenu(classes, {"logic_graph", "missing_class"});
    CHECK(menu.label == "Add entity");
    REQUIRE(menu.sub.size() == 8);   // the recent class, a separator, the two groups, the two single classes, a separator, the class without an underscore
    CHECK(menu.sub[0].label == "logic_graph");   // recent; "missing_class" is not a class and is dropped
    CHECK(menu.sub[0].action == "entity.add_at");
    CHECK(menu.sub[0].params["classname"] == "logic_graph");
    CHECK(menu.sub[1].separator);
    CHECK(menu.sub[2].label == "func");
    REQUIRE(menu.sub[2].sub.size() == 2);
    CHECK(menu.sub[2].sub[0].label == "door");
    CHECK(menu.sub[2].sub[1].label == "door_rotating");
    CHECK(menu.sub[3].label == "light");
    REQUIRE(menu.sub[3].sub.size() == 3);
    CHECK(menu.sub[3].sub[0].label == "point");
    CHECK(menu.sub[3].sub[1].label == "sky");
    CHECK(menu.sub[3].sub[2].label == "spot");
    CHECK(menu.sub[4].label == "info_player_start");   // a group of one class is listed under its full name
    CHECK(menu.sub[5].label == "logic_graph");
    CHECK(menu.sub[6].separator);
    CHECK(menu.sub[7].label == "transformPoint");
    std::vector<const tools::MenuEntry*> all;
    leaves(menu.sub, all);
    REQUIRE(all.size() == 9);   // the recent class, the two doors, the three lights, the two single classes and the class without an underscore
    for (const tools::MenuEntry* e : all) {
        INFO("leaf " << e->label);
        CHECK(e->action == "entity.add_at");
        CHECK(e->params["classname"] == (e->label == "door" ? "func_door" : e->label == "door_rotating" ? "func_door_rotating"
                                                                                   : e->label == "point" ? "light_point"
                                                                                   : e->label == "sky" ? "light_sky"
                                                                                   : e->label == "spot" ? "light_spot" : e->label));
    }
    CHECK(tools::addEntityMenu({}, {}).sub.empty());   // no classes: nothing to add
    // the tooltip is the class and the first line of its description
    const auto described = tools::addEntityMenu({"light_point"}, {}, [](const std::string& name) {
        return name == "light_point" ? std::string("A point light.\nIt shines in every direction.") : std::string();
    });
    REQUIRE(described.sub.size() == 1);
    CHECK(described.sub[0].tooltip == "light_point: A point light.");
    CHECK(tools::addEntityMenu({"light_point"}, {}).sub[0].tooltip == "light_point");
}

TEST_CASE("add entity: the object menu starts with it when the game's classes are loaded, the mesh menu does not") {
    WithDefs f;
    const auto entries = f.window.contextEntries(std::nullopt);
    REQUIRE(entries.size() > 2);
    CHECK(entries[0].label == "Add entity");
    REQUIRE_FALSE(entries[0].sub.empty());
    CHECK(entries[1].separator);
    CHECK(entries[2].label == "Make entity");   // the entries that were there stay as they were
    bool inMesh = false;
    for (const tools::MenuEntry& e : tools::meshContextMenu()) inMesh = inMesh || e.label == "Add entity";
    CHECK_FALSE(inMesh);
    auto menu = f.window.contextMenuOf(entries, nullptr);
    CHECK(menu->toolTipsVisible());
    QAction* a = find(*menu, "entity.add_at", "point");
    REQUIRE(a);
    CHECK(a->toolTip() == QStringLiteral("light_point: A point light."));
    CHECK(a->statusTip() == a->toolTip());
    CHECK(a->isEnabled());   // a document is open and the leaf names a class
}

TEST_CASE("add entity: a point class rests on the surface where the right-click was, snapped to the grid, one undo step") {
    WithDefs f;
    ui::MainWindow& w = f.window;
    const render::Ray ray{{2.3, 10, 4.7}, {0, -1, 0}};   // straight down: with no picker the ground at y = 0 is what it hits
    CHECK(w.addEntityAt("light_point", ray));
    REQUIRE(w.document()->entities.size() == 2);
    const doc::EntityNode* e = entityOfClass(w, "light_point");
    REQUIRE(e);
    CHECK(e->typed.origin.x == doctest::Approx(2.5));   // snapped to the 0.5 m grid ...
    CHECK(e->typed.origin.z == doctest::Approx(4.5));
    CHECK(e->typed.origin.y == doctest::Approx(0.25));   // ... and resting on y = 0: the class box pushed up
    REQUIRE(w.selection().items().size() == 1);
    CHECK(w.selection().items()[0].entityId == e->typed.id);
    w.undo();
    CHECK(w.document()->entities.size() == 1);
    REQUIRE(w.recentAddClasses().size() == 1);
    CHECK(w.recentAddClasses()[0] == "light_point");
    const auto entries = w.contextEntries(std::nullopt);   // the class just added is offered first
    REQUIRE_FALSE(entries.empty());
    CHECK(entries[0].label == "Add entity");
    CHECK(entries[0].sub[0].label == "light_point");
}

TEST_CASE("add entity: a brush class takes the selected brushes, or gets a box brush of the active texture") {
    WithDefs f;
    ui::MainWindow& w = f.window;
    const render::Ray ray{{2.3, 10, 4.7}, {0, -1, 0}};
    w.setActiveTexture("dev/blue");
    CHECK(w.addEntityAt("func_door", ray));   // nothing selected: a new entity with one box brush
    REQUIRE(w.document()->entities.size() == 2);
    const doc::EntityNode* e = entityOfClass(w, "func_door");
    REQUIRE(e);
    REQUIRE(e->brushes.size() == 1);
    const core::Brush& brush = e->brushes[0]->brush;
    CHECK(brush.faces.size() == 6);
    for (const core::BrushFace& face : brush.faces) CHECK(face.texture == "dev/blue");
    core::Vec3 lo, hi;
    REQUIRE(brush.bounds(lo, hi));
    CHECK(lo.x == doctest::Approx(1.5));   // two metres on the 0.5 m grid, centred on the snapped point, resting on y = 0
    CHECK(hi.x == doctest::Approx(3.5));
    CHECK(lo.y == doctest::Approx(0));
    CHECK(hi.y == doctest::Approx(2));
    CHECK(lo.z == doctest::Approx(3.5));
    CHECK(hi.z == doctest::Approx(5.5));
    REQUIRE(w.selection().items().size() == 1);
    CHECK(w.selection().items()[0].entityId == e->typed.id);
    w.undo();
    CHECK(w.document()->entities.size() == 1);
    // two brushes selected: they become the func_door (today's Make entity), one undo step
    w.selection().selectMany(*w.document(), {doc::SelRef::brush("w", "a"), doc::SelRef::brush("w", "b")});
    CHECK(w.addEntityAt("func_door", ray));
    REQUIRE(w.document()->entities.size() == 2);
    CHECK(brushCount(w, "w") == 0);
    const doc::EntityNode* door = entityOfClass(w, "func_door");
    REQUIRE(door);
    CHECK(door->brushes.size() == 2);
    w.undo();
    CHECK(brushCount(w, "w") == 2);
    CHECK(w.document()->entities.size() == 1);
    REQUIRE(w.recentAddClasses().size() == 1);
    CHECK(w.recentAddClasses()[0] == "func_door");
}

TEST_CASE("add entity: the registry action needs a class and a map and adds where the right-click was") {
    WithDefs f;
    ui::MainWindow& w = f.window;
    const actions::ActionDef* def = w.registry().find("entity.add_at");
    REQUIRE(def);
    CHECK(def->label == "Add entity here");
    CHECK(def->category == "Edit");
    ui::UiEnv ui{&w, nullptr};
    actions::ActionEnv env;
    env.app = &ui;
    CHECK_FALSE(w.registry().isEnabled(*def, env, nlohmann::json{{"classname", ""}}));
    CHECK(w.registry().isEnabled(*def, env, nlohmann::json{{"classname", "light_point"}}));
    CHECK_FALSE(w.registry().run("entity.add_at", env, nlohmann::json{{"classname", ""}}));
    CHECK(w.document()->entities.size() == 1);
    // no right-click happened, so the action has no ray and falls back to the camera (here: no viewport, the origin)
    CHECK_FALSE(w.takeAddAtRay().has_value());
    CHECK(w.registry().run("entity.add_at", env, nlohmann::json{{"classname", "light_point"}}));
    REQUIRE(w.document()->entities.size() == 2);
    const doc::EntityNode* added = entityOfClass(w, "light_point");
    REQUIRE(added);
    CHECK(added->typed.origin.x == doctest::Approx(0));
    CHECK(added->typed.origin.y == doctest::Approx(0.25));
}

TEST_CASE("add entity: worldspawn is never offered, not even from the recent list") {
    const auto menu = tools::addEntityMenu({"worldspawn", "func_door", "func_button", "light"}, {"worldspawn"});
    const std::function<bool(const std::vector<tools::MenuEntry>&)> has = [&](const std::vector<tools::MenuEntry>& list) {
        for (const tools::MenuEntry& e : list)
            if (e.label == "worldspawn" || e.params.value("classname", std::string()) == "worldspawn" || has(e.sub)) return true;
        return false;
    };
    CHECK_FALSE(has(menu.sub));
    REQUIRE_FALSE(menu.sub.empty());
    CHECK(menu.sub.front().label == "func");   // no recent entry, so no leading separator
}
