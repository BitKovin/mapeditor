// DX.12, the small items: class-named entity ids, the Save button's dot, the graph name in the Outliner, and what the dialogs remember per game folder.
#include <doctest.h>

#include <fstream>

#include <iterator>

#include <QPushButton>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QAction>
#include <QSettings>
#include <QTemporaryDir>

#include <filesystem>
#include <set>

#include "doc/edit.h"
#include "doc/io.h"
#include "tools/box_tool.h"
#include "render/line_vertex.h"
#include "tools/entity_edit.h"
#include "tools/visibility.h"
#include "tools/outliner.h"
#include "ui/asset_picker.h"
#include "ui/main_toolbar.h"
#include "ui/main_window.h"

using namespace native;
namespace fs = std::filesystem;

namespace {

std::shared_ptr<const doc::DocumentVersion> emptyDoc() {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    return r.version;
}

} // namespace

TEST_CASE("small: a new entity's id starts with its class") {
    std::set<std::string> seen;
    for (int i = 0; i < 200; ++i) {
        const std::string id = tools::newEntityId("func_door");
        CHECK(id.rfind("func_door_", 0) == 0);
        CHECK(id.size() == std::string("func_door_").size() + 6);
        CHECK(id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos);
        seen.insert(id);
    }
    CHECK(seen.size() == 200);
    CHECK(tools::newEntityId("").rfind("entity_", 0) == 0);
    const tools::EditResult added = tools::addPointEntity(emptyDoc(), "light_point", {0, 0, 0}, {}, std::nullopt);
    REQUIRE(added.version);
    CHECK(added.version->entities.back()->typed.id.rfind("light_point_", 0) == 0);
}

TEST_CASE("small: a logic_graph row names its graph") {
    tools::EditResult added = tools::addPointEntity(emptyDoc(), "logic_graph", {0, 0, 0}, {{"graph", "graphs/open_door.rgraph.json"}}, std::nullopt);
    REQUIRE(added.version);
    const tools::OutlinerModel model = tools::buildOutliner(*added.version, {}, {}, {});
    REQUIRE(model.rows.size() == 1);
    CHECK(model.rows[0].detail.rfind("open_door \xC2\xB7 logic_graph_", 0) == 0);
    tools::OutlinerState state;
    state.query = "open_door";   // and it is found by that name
    CHECK(tools::buildOutliner(*added.version, {}, {}, state).rows.size() == 1);
}

TEST_CASE("small: the Save button carries a dot while there is something to save") {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    ui::MainWindow window(sv);
    window.setDocument(emptyDoc(), true);
    const auto* bar = window.findChild<ui::MainToolBar*>();
    REQUIRE(bar);
    const QAction* save = bar->find("file.save");
    REQUIRE(save);
    CHECK_FALSE(save->property("dirty").toBool());
    const tools::EditResult added = tools::addPointEntity(window.document(), "light_point", {0, 0, 0}, {}, std::nullopt);
    REQUIRE(added.version);
    window.setDocument(added.version, false);
    CHECK(save->property("dirty").toBool());
    window.setDocument(window.document(), true);
    CHECK_FALSE(save->property("dirty").toBool());
}

TEST_CASE("small: dialogs remember folders and the picker its size, per game folder") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string root = dir.path().toStdString();
    fs::create_directories(root + "/a/deep");
    fs::create_directories(root + "/b");
    QSettings settings(dir.filePath("layout.ini"), QSettings::IniFormat);
    ui::Services sv;
    sv.settings = &settings;
    sv.assetsRoot = root + "/a";
    ui::MainWindow window(sv);
    const QString fallback = QStringLiteral("nowhere");
    CHECK(window.lastFolder("maps", fallback) == fallback);
    window.rememberFolder("maps", dir.filePath("a/deep/one.map.json"));
    CHECK(window.lastFolder("maps", fallback) == dir.filePath("a/deep"));
    CHECK(window.lastFolder("export", fallback) == fallback);
    {
        ui::AssetPicker picker(dir.filePath("a"), {".png"}, {});
        picker.resize(700, 520);
        picker.setBrowseFolder(dir.filePath("a/deep"));
        window.rememberPicker(picker);
    }
    ui::AssetPicker again(dir.filePath("a"), {".png"}, {});
    window.restorePicker(again);
    CHECK(again.size() == QSize(700, 520));
    CHECK(again.browseFolder() == dir.filePath("a/deep"));
    window.setAssetsRoot(root + "/b");   // another game has its own
    CHECK(window.lastFolder("maps", fallback) == fallback);
}

// PG.16: every point class of the shipped definitions gets the angle handle (as in the Shell: not decals, not brush entities).
TEST_CASE("small: the angle handle is offered for every point class") {
    const core::EntityDefinitions defs = core::loadEntityDefinitions(fs::path(NATIVE_ASSETS_DIR).parent_path().parent_path() / "core" / "assets" / "entities.ent");
    REQUIRE(defs.classes.size() > 10);
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    ui::MainWindow window(sv);
    int checked = 0;
    for (const core::EntClass& c : defs.classes) {
        if (c.kind != core::EntClass::Kind::Point) continue;
        CAPTURE(c.name);
        const tools::EditResult added = tools::addPointEntity(emptyDoc(), c.name, {0, 0, 0}, {}, std::nullopt);
        REQUIRE(added.version);
        window.setDocument(added.version, true);
        window.selection().select(added.select.front());
        CHECK(window.angleHandleTip().has_value() == (c.name != "decal"));
        ++checked;
    }
    CHECK(checked > 10);
}

TEST_CASE("hide groups are the game's: read from game_profile.json, written when the list changes, not when one is switched on") {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    ui::MainWindow window(sv);
    std::vector<QString> errors;
    window.setErrorHandler([&](const QString& m) { errors.push_back(m); });
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();
    const std::filesystem::path file = root / "game_profile.json";
    const auto write = [&](const std::string& text) { std::ofstream(file, std::ios::binary | std::ios::trunc) << text; };
    const auto read = [&] {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    write(R"({"pixelsPerMeter": 64, "hideGroups": ["trigger_*", "clip_*"]})");
    window.setAssetsRoot(root.string());
    const auto patterns = [&] { return tools::rulePatterns(window.hideState().rules); };
    CHECK(patterns() == std::vector<std::string>{"trigger_*", "editor_playable_area", "clip_*"});   // the presets always stay

    const std::string before = read();
    auto rules = window.hideState().rules;
    rules[0].enabled = true;
    window.setHideRules(rules);
    CHECK(read() == before);   // on / off is each developer's own

    window.setHideRules(tools::addRule(window.hideState().rules, "func_detail"));
    const nlohmann::json j = nlohmann::json::parse(read());
    CHECK(j.value("pixelsPerMeter", 0) == 64);
    CHECK(j.at("hideGroups") == nlohmann::json({"trigger_*", "editor_playable_area", "clip_*", "func_detail"}));

    write("{ broken");
    window.setHideRules(tools::addRule(window.hideState().rules, "func_other"));
    CHECK(read() == "{ broken");   // never overwrite a file that does not load
    CHECK(errors.size() == 1);
}

TEST_CASE("small: undo selection brings the earlier selection back without touching the map") {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    ui::MainWindow window(sv);
    tools::EditResult one = tools::addPointEntity(emptyDoc(), "light_point", {0, 0, 0}, {}, std::nullopt);
    REQUIRE(one.version);
    tools::EditResult two = tools::addPointEntity(one.version, "light_point", {2, 0, 0}, {}, std::nullopt);
    REQUIRE(two.version);
    window.setDocument(two.version, true);
    const std::string a = one.version->entities.back()->typed.id, b = two.version->entities.back()->typed.id;
    window.selection().select(doc::SelRef::entity(a));
    window.selection().select(doc::SelRef::entity(b));
    CHECK(window.selectionBack());
    CHECK(window.selection().items() == std::vector<doc::SelRef>{doc::SelRef::entity(a)});
    CHECK(window.selectionBack());
    CHECK(window.selection().empty());
    CHECK_FALSE(window.selectionBack());
    CHECK(window.selectionForward());
    CHECK(window.selectionForward());
    CHECK(window.selection().items() == std::vector<doc::SelRef>{doc::SelRef::entity(b)});
    CHECK(window.document() == two.version);
}

TEST_CASE("small: the array dialog makes the copies, paste in place keeps the place") {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    ui::MainWindow window(sv);
    tools::EditResult added = tools::addPointEntity(emptyDoc(), "light_point", {1, 2, 3}, {}, std::nullopt);
    REQUIRE(added.version);
    window.setDocument(added.version, true);
    window.selection().select(doc::SelRef::entity(added.version->entities.back()->typed.id));
    const size_t before = window.document()->entities.size();
    QDialog* d = window.openArrayDialog(false, false);
    d->findChild<QSpinBox*>(QStringLiteral("count"))->setValue(2);
    d->findChild<QDoubleSpinBox*>(QStringLiteral("x"))->setValue(4);
    d->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    REQUIRE(window.document()->entities.size() == before + 2);
    CHECK(window.document()->entities.back()->typed.origin.x == doctest::Approx(9));

    CHECK(window.copySelected());
    CHECK(window.pasteClipboard());
    CHECK(window.document()->entities.back()->typed.origin.x == doctest::Approx(9));
    CHECK(window.document()->entities.back()->typed.origin.z == doctest::Approx(3));
}

TEST_CASE("small: the scale figure is put down and taken away, and goes with its map") {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    ui::MainWindow window(sv);
    window.setDocument(emptyDoc(), true);
    CHECK_FALSE(window.scaleFigure());
    window.toggleScaleFigure();
    CHECK(window.scaleFigure());
    window.toggleScaleFigure();
    CHECK_FALSE(window.scaleFigure());
    window.toggleScaleFigure();
    window.setDocument(emptyDoc(), true);
    CHECK_FALSE(window.scaleFigure());
}

TEST_CASE("small: the temporary pivot is what rotate 90 turns around, and origins can be put on it") {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    ui::MainWindow window(sv);
    tools::EditResult added = tools::addPointEntity(emptyDoc(), "light_point", {4, 0, 0}, {}, std::nullopt);
    REQUIRE(added.version);
    window.setDocument(added.version, true);
    const std::string id = added.version->entities.back()->typed.id;
    window.selection().select(doc::SelRef::entity(id));
    window.setPivot({0, 0, 0});
    REQUIRE(window.rotateSelected90(1));
    const core::Vec3 o = window.document()->entities.back()->typed.origin;
    CHECK(o.x == doctest::Approx(0));
    CHECK(std::abs(o.z) == doctest::Approx(4));
    window.clearPivot();
    CHECK_FALSE(window.pivotPoint());
    REQUIRE(window.rotateSelected90(1));   // about its own middle: it stays
    CHECK(std::abs(window.document()->entities.back()->typed.origin.z) == doctest::Approx(4));
    window.setPivot({1, 1, 1});
    window.setDocument(emptyDoc(), true);
    CHECK_FALSE(window.pivotPoint());
}

TEST_CASE("small: x-ray draws the twelve edges of a selected box, once each") {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    ui::MainWindow window(sv);
    tools::EditResult added = tools::addBrushEntity(emptyDoc(), "func_detail", {0, 0, 0}, {1, 1, 1}, "dev/grey");
    REQUIRE(added.version);
    window.setDocument(added.version, true);
    window.selection().select(doc::SelRef::entity(added.version->entities.back()->typed.id));
    CHECK(window.xrayLines().empty());
    window.setXraySelection(true);
    CHECK(window.xrayLines().size() == 24);
    window.selection().clear();
    CHECK(window.xrayLines().empty());
}
