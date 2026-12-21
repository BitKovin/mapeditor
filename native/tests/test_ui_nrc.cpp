// BR.2: the shipped keymap follows the owner's NetRadiant Custom shortcuts, mode keys toggle back to Select, the new selection / clipboard commands, and
// the second keymap profile. Offscreen platform, the window is never shown, no GPU.
#include <doctest.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>

#include <QDir>
#include <QStatusBar>
#include <QTemporaryDir>

#include "app/actions/keymap.h"
#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "tools/edit_ops.h"
#include "tools/select_ops.h"
#include "ui/app_actions.h"
#include "ui/main_window.h"

using namespace native;
using doc::SelRef;

namespace {

std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    REQUIRE_MESSAGE(f.good(), path);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

// "Name=Key" lines of the [Commands] section of NetRadiant Custom's shortcut file.
std::map<std::string, std::string> nrcShortcuts() {
    std::istringstream in(slurp(std::string(NATIVE_ASSETS_DIR) + "/../../native_rewrite/reference/netradiant_custom_shortcuts.ini"));
    std::map<std::string, std::string> out;
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const size_t eq = line.find('=');
        if (eq != std::string::npos && eq + 1 < line.size()) out[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return out;
}

// NetRadiant writes GTK accelerator names.
std::string chordOf(std::string key) {
    const auto swap = [&key](const std::string& from, const std::string& to) {
        const size_t at = key.rfind(from);
        if (at != std::string::npos && at + from.size() == key.size()) key.replace(at, from.size(), to);
    };
    if (key.rfind("Num+", 0) == 0 && key.size() == 5 && key[4] >= '0' && key[4] <= '9') return std::string("Numpad ") + key[4];
    swap("Num++", "Numpad +");
    swap("Num+-", "Numpad -");
    swap("Return", "Enter");
    swap("PgUp", "PageUp");
    swap("PgDown", "PageDown");
    swap("Esc", "Escape");
    return key;
}

struct Row {
    const char* nrc;
    const char* action;
    const char* context;
};

// Every command of the table of 18_HANDOVER_TODO.md (BR.2) that the editor has: it must sit on NetRadiant Custom's key.
const Row kSameKey[] = {
    {"MouseDragOrTransform", "tool.set", "area:viewport"},      {"MouseTranslate", "gizmo.mode", "area:viewport"},
    {"MouseBuild", "tool.toggle", "area:viewport"},             {"DragVertices", "tool.component", "area:viewport"},
    {"DragEdges", "tool.component", "area:viewport"},           {"DragFaces", "tool.component", "area:viewport"},
    {"ToggleClipper", "brush.clipper", "area:viewport"},        {"ClipperClip", "brush.clip_back", "brush:clipper"},
    {"ClipperSplit", "brush.clip_both", "brush:clipper"},       {"ClipperFlip", "brush.clip_flip", "brush:clipper"},
    {"CloneSelection", "edit.duplicate", "area:viewport"},      {"CloneSelectionAndMakeUnique", "edit.duplicate_unique", "area:viewport"},
    {"DeleteSelection", "edit.delete", "area:viewport"},        {"DeleteSelection2", "edit.delete", "area:viewport"},
    {"UnSelectSelection", "edit.select_none", "tool:select"},   {"UnSelectSelection2", "edit.select_none", "tool:select"},
    {"InvertSelection", "edit.select_invert", "area:viewport"}, {"HideSelected", "edit.hide", "area:viewport"},
    {"ShowHidden", "edit.unhide_all", "area:viewport"},         {"SelectAllOfType", "edit.select_similar", "area:viewport"},
    {"SelectTextured", "edit.select_similar", "area:viewport"}, {"ExpandSelectionToPrimitives", "edit.select_expand", "area:viewport"},
    {"ExpandSelectionToEntities", "edit.select_expand", "area:viewport"},
    {"SelectConnectedEntities", "edit.select_connected", "area:viewport"},
    {"EntitiesConnect", "edit.connect", "area:viewport"},       {"SelectNudgeLeft", "edit.nudge", "area:viewport"},
    {"SelectNudgeRight", "edit.nudge", "area:viewport"},        {"SelectNudgeUp", "edit.nudge", "area:viewport"},
    {"SelectNudgeDown", "edit.nudge", "area:viewport"},         {"MoveSelectionUP", "edit.nudge", "area:viewport"},
    {"MoveSelectionDOWN", "edit.nudge", "area:viewport"},       {"SnapToGrid", "brush.snap", "area:viewport"},
    {"CSGWrapMerge", "brush.merge", "area:viewport"},           {"EntityMovePrimitivesToLast", "edit.move_to_entity", "area:viewport"},
    {"MakeDetail", "edit.make_entity", "area:viewport"},        {"MakeStructural", "edit.ungroup", "area:viewport"},
    {"PasteToCamera", "edit.paste_camera", "area:viewport"},    {"MoveToCamera", "edit.move_to_camera", "area:viewport"},
    {"XYFocusOnSelected", "view.frame_selection", "area:viewport"},
    {"CenterView", "view.frame_all", "area:viewport"},          {"NextView", "view.next_viewport", "area:viewport"},
    {"CameraModePrev", "camera.mode_cycle", "area:viewport"},   {"CameraModeNext", "camera.mode_cycle", "area:viewport"},
    {"MaximizeView", "view.maximize", "area:viewport"},         {"Fullscreen", "view.fullscreen", "global"},
    {"GridDown", "grid.smaller", "area:viewport"},              {"GridUp", "grid.larger", "area:viewport"},
    {"TogTexLock", "texture.uv_lock", "area:viewport"},         {"FitTexture", "texture.fit", "area:viewport"},
    {"TextureReset/Cap", "texture.reset", "area:viewport"},     {"TexShiftLeft", "texture.shift", "area:viewport"},
    {"TexShiftRight", "texture.shift", "area:viewport"},        {"TexShiftUp", "texture.shift", "area:viewport"},
    {"TexShiftDown", "texture.shift", "area:viewport"},         {"TexScaleLeft", "texture.scale", "area:viewport"},
    {"TexScaleRight", "texture.scale", "area:viewport"},        {"TexScaleUp", "texture.scale", "area:viewport"},
    {"TexScaleDown", "texture.scale", "area:viewport"},         {"TexRotateClock", "texture.rotate", "area:viewport"},
    {"TexRotateCounter", "texture.rotate", "area:viewport"},    {"ToggleEntityInspector", "view.details.toggle", "area:viewport"},
    {"ToggleTextures", "view.textures.toggle", "area:viewport"}, {"EntityList", "view.outliner.toggle", "area:viewport"},
    {"MapInfo", "view.stats.toggle", "area:viewport"},          {"ToggleConsole", "view.messages.toggle", "area:viewport"},
    {"Preferences", "file.settings", "area:viewport"},          {"ShowSize2d", "view.sizes", "area:viewport"},
    {"Undo", "edit.undo", "global"},                            {"Redo", "edit.redo", "global"},
    {"Redo2", "edit.redo", "global"},                           {"Copy", "edit.copy", "area:viewport"},
    {"Paste", "edit.paste", "area:viewport"},                   {"ViewTop", "camera.mode", "area:viewport"},
    {"ViewFront", "camera.mode", "area:viewport"},              {"ViewSide", "camera.mode", "area:viewport"},
};

// The owner's exceptions (18 §1): NetRadiant's key is taken by G R S or a mesh key, so the command sits elsewhere.
const std::pair<const char*, Row> kMoved[] = {
    {"Ctrl+W", {"MouseRotate", "gizmo.mode", "area:viewport"}},
    {"Shift+W", {"MouseScale", "gizmo.mode", "area:viewport"}},
    {"Shift+S", {"SurfaceInspector", "view.surface.toggle", "area:viewport"}},
    {"R", {"MouseRotate", "transform.rotate", "area:viewport"}},
    {"G", {"MouseUV", "transform.grab", "area:viewport"}},
    {"S", {"SurfaceInspector", "transform.scale", "area:viewport"}},
    {"Tab", {"CameraFocusOnSelected", "mesh.toggle", "area:viewport"}},
    {"Ctrl+H", {"FilterHintsSkips", "brush.hollow", "area:viewport"}},
};

actions::Keymap shipped() {
    actions::Keymap k;
    std::string error;
    REQUIRE_MESSAGE(k.loadPreset(slurp(std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json"), &error), error);
    return k;
}

bool bound(const actions::Keymap& k, const std::string& action, const std::string& context, const std::string& input) {
    actions::Binding want;
    std::string error;
    if (!actions::makeBinding(action, context, input, nullptr, false, want, &error)) return false;
    for (const actions::Binding& b : k.effective())
        if (b.action == action && b.context == context && b.input == want.input) return true;
    return false;
}

std::shared_ptr<const doc::DocumentVersion> scene() {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::Entity w;
    w.id = "w";
    w.classname = "worldspawn";
    w.brushes.push_back(core::Brush::makeBox("a", {0, 0, 0}, {1, 1, 1}, "dev/grey"));
    w.brushes.push_back(core::Brush::makeBox("b", {4, 0, 0}, {5, 1, 1}, "dev/grey"));
    REQUIRE(ed.addEntity(w));
    core::Entity door;
    door.id = "door";
    door.classname = "func_detail";
    door.keyvalues["targetname"] = "gate";
    door.brushes.push_back(core::Brush::makeBox("d1", {8, 0, 0}, {9, 1, 1}, "dev/grey"));
    door.brushes.push_back(core::Brush::makeBox("d2", {10, 0, 0}, {11, 1, 1}, "dev/grey"));
    REQUIRE(ed.addEntity(door));
    core::Entity button;
    button.id = "button";
    button.classname = "info_null";
    button.origin = {20, 0, 0};
    button.refs["target"] = core::RefTargets({std::string("door")});
    REQUIRE(ed.addEntity(button));
    const auto v = ed.finish();
    REQUIRE(v);
    return v;
}

ui::Services services(const std::string& userKeymap = {}) {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    sv.userKeymapPath = userKeymap;
    return sv;
}

struct Fixture {
    ui::MainWindow window;
    Fixture() : window(services()) { window.setDocument(scene(), true); }
    bool key(const std::string& name, uint8_t mods = 0) {
        std::vector<std::string> contexts = {"window:main", "area:viewport", "view:perspective", "view:fly"};
        contexts.push_back(window.tool() == ui::MainWindow::Tool::Box ? "tool:box" : "tool:select");
        if (window.meshMode()) {
            contexts.push_back("mode:mesh");
            contexts.push_back("mode:mesh.vertex");
        }
        if (window.clipperActive()) contexts.push_back("brush:clipper");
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
    size_t brushesOf(const char* entity) {
        const int e = window.document()->findEntity(entity);
        return e < 0 ? 0 : window.document()->entities[static_cast<size_t>(e)]->brushes.size();
    }
};

}   // namespace

TEST_CASE("BR.2: the shipped keys are NetRadiant Custom's, apart from the owner's exceptions") {
    const std::map<std::string, std::string> nrc = nrcShortcuts();
    REQUIRE(nrc.size() > 100);
    const actions::Keymap k = shipped();
    for (const Row& r : kSameKey) {
        const auto it = nrc.find(r.nrc);
        REQUIRE_MESSAGE(it != nrc.end(), r.nrc);
        CHECK_MESSAGE(bound(k, r.action, r.context, chordOf(it->second)), r.nrc << " (" << it->second << ") should run " << r.action);
    }
    for (const auto& [input, r] : kMoved) CHECK_MESSAGE(bound(k, r.action, r.context, input), input << " should run " << r.action);
    CHECK(k.conflicts().empty());
}

TEST_CASE("BR.2: a mode key pressed twice goes back to the select tool") {
    Fixture f;
    using Tool = ui::MainWindow::Tool;
    REQUIRE(f.key("B"));
    CHECK(f.window.tool() == Tool::Box);
    CHECK(f.window.statusBar()->currentMessage().contains(QStringLiteral("press B again")));
    REQUIRE(f.key("B"));
    CHECK(f.window.tool() == Tool::Select);

    f.window.selection().select(SelRef::brush("w", "a"));
    REQUIRE(f.key("X"));
    CHECK(f.window.clipperActive());
    REQUIRE(f.key("X"));
    CHECK_FALSE(f.window.clipperActive());

    for (const auto& [name, element] : std::vector<std::pair<std::string, tools::mesh::SelMode>>{
             {"V", tools::mesh::SelMode::Vertex}, {"E", tools::mesh::SelMode::Edge}, {"F", tools::mesh::SelMode::Face}}) {
        CAPTURE(name);
        f.window.selection().select(SelRef::brush("w", "a"));
        REQUIRE(f.window.componentMode(element));
        CHECK(f.window.meshMode());
        CHECK(f.window.meshElement() == element);
        REQUIRE(f.window.componentMode(element));
        CHECK_FALSE(f.window.meshMode());
    }
    f.window.selection().select(SelRef::brush("w", "a"));
    REQUIRE(f.key("V"));
    CHECK(f.window.meshMode());
    REQUIRE(f.key("V"));
    CHECK_FALSE(f.window.meshMode());

    REQUIRE(f.key("B"));
    f.window.runAction("gizmo.mode", {{"mode", "move"}});   // W needs a viewport; the action does the same
    REQUIRE(f.key("Q"));
    CHECK(f.window.tool() == Tool::Select);
}

TEST_CASE("BR.2: expand, connected, connect, move to entity and clone unique") {
    Fixture f;
    f.window.selection().select(SelRef::brush("door", "d1"));
    REQUIRE(f.key("E", actions::kShift));
    CHECK(tools::selectedEntityIds(*f.window.document(), f.window.selection().items()) == std::vector<std::string>{"door"});
    CHECK(f.window.selection().items().size() >= 1);

    REQUIRE(f.window.selectRelated(true));   // the button targets the door
    const auto ids = tools::selectedEntityIds(*f.window.document(), f.window.selection().items());
    CHECK(std::find(ids.begin(), ids.end(), "button") != ids.end());
    CHECK(std::find(ids.begin(), ids.end(), "door") != ids.end());

    // a copy of the pair: the copied button targets the copied door, whose name gets a suffix
    REQUIRE(f.window.duplicateUniqueSelected());
    const doc::DocumentVersion& d = *f.window.document();
    std::string copyDoor, copyButton;
    for (const auto& e : d.entities) {
        if (e->typed.classname == "func_detail" && e->typed.id != "door") copyDoor = e->typed.id;
        if (e->typed.classname == "info_null" && e->typed.id != "button") copyButton = e->typed.id;
    }
    REQUIRE_FALSE(copyDoor.empty());
    REQUIRE_FALSE(copyButton.empty());
    CHECK(d.entities[static_cast<size_t>(d.findEntity(copyDoor))]->typed.keyvalues.at("targetname") == "gate_2");
    CHECK(d.entities[static_cast<size_t>(d.findEntity(copyButton))]->typed.refs.at("target").paths == std::vector<std::string>{copyDoor});
    CHECK(d.entities[static_cast<size_t>(d.findEntity("button"))]->typed.refs.at("target").paths == std::vector<std::string>{"door"});

    // move a world brush into the door (the door's brush selected last)
    f.window.selection().selectMany(*f.window.document(), {SelRef::brush("w", "a"), SelRef::brush("door", "d1")});
    REQUIRE(f.key("M", actions::kCtrl));
    CHECK(f.brushesOf("door") == 3);
    CHECK(f.brushesOf("w") == 1);

    f.window.selection().selectMany(*f.window.document(), {SelRef::entity("button"), SelRef::entity(copyButton)});
    REQUIRE(f.key("K", actions::kCtrl));
    const doc::DocumentVersion& after = *f.window.document();
    CHECK(after.entities[static_cast<size_t>(after.findEntity("button"))]->typed.refs.at("target").paths == std::vector<std::string>{copyButton});
}

TEST_CASE("BR.2: the keys of before are a second profile") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    ui::MainWindow window(services(dir.filePath("keymaps/default.json").toStdString()));
    const std::vector<std::string> names = window.keymapNames();
    CHECK(std::find(names.begin(), names.end(), "blender") != names.end());
    CHECK(window.keymap().displayText("tool.set", {{"tool", "select"}}) == "Q");
    REQUIRE(window.switchKeymap("blender").empty());
    CHECK(window.keymap().displayText("tool.set", {{"tool", "select"}}) == "V");
    CHECK(window.keymap().displayText("gizmo.mode", {{"mode", "rotate"}}) == "E");
    CHECK(window.keymap().displayText("edit.group") == "Ctrl+G");
    CHECK(window.keymap().displayText("brush.merge") == "Ctrl+M");
    CHECK(window.keymap().conflicts().empty());
    REQUIRE(window.switchKeymap("default").empty());
    CHECK(window.keymap().displayText("tool.set", {{"tool", "select"}}) == "Q");
}
