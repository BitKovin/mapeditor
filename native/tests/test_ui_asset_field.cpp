// DX.6: the asset field in Details: the game folder's file list as pure functions, the picker dialog, the missing mark and undo in the
// details row, and the Reveal / Open context menu (its actions are read, never run).
#include <doctest.h>

#include <QAction>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QFile>
#include <QTemporaryDir>
#include <QToolButton>

#include <filesystem>
#include <fstream>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "tools/asset_picker_model.h"
#include "ui/asset_picker.h"
#include "ui/details_panel.h"
#include "ui/main_window.h"

using namespace native;

namespace {

ui::Services services() {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    return sv;
}

// Writes `text` to `path` (the folders are created first).
void writeFile(const std::filesystem::path& path, const std::string& text) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    REQUIRE(out.good());
    out << text;
}

// The test tree: models/a.obj, models/b.GLB, models/c.txt, .git/x.obj (skipped) and sounds/s.wav.
std::filesystem::path makeTree(const std::filesystem::path& root) {
    writeFile(root / "models/a.obj", "v 0 0 0");
    writeFile(root / "models/b.GLB", "glTF");
    writeFile(root / "models/c.txt", "text");
    writeFile(root / ".git/x.obj", "v 0 0 0");
    writeFile(root / "sounds/s.wav", "RIFF");
    return root;
}

// The game's classes of these tests: one point class with a model key.
const char* kAssetEnt = R"(<classes>
<point name="asset_test" color="1 1 1" box="-8 -8 -8 8 8 8">
A test point with a model key.
    <model key="model" name="Model" value="" />
</point>
</classes>
)";

// A window with those definitions and one entity of the class selected, its model key set to a file that does not exist.
struct WithModel {
    QTemporaryDir dir;
    ui::MainWindow window;
    WithModel() : window(services()) {
        REQUIRE(dir.isValid());
        const std::string root = dir.path().toStdString();
        {
            std::ofstream out(root + "/entities.ent", std::ios::binary);
            REQUIRE(out.good());
            out << kAssetEnt;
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
        w.brushes.push_back(core::Brush::makeBox("a", {0, 0, 0}, {4, 2, 3}, "dev/grey"));
        REQUIRE(ed.addEntity(w));
        core::Entity p;
        p.id = "p";
        p.classname = "asset_test";
        p.keyvalues["model"] = "models/missing.obj";
        REQUIRE(ed.addEntity(p));
        const auto v = ed.finish();
        REQUIRE(v);
        window.setDocument(v, true);
        window.selection().select(doc::SelRef::entity("p"));
        window.details()->refreshNow();
    }
};

} // namespace

TEST_CASE("asset field: the extensions, the game-relative paths and the file list are pure functions of the game folder") {
    CHECK(tools::assetExtensions("model", "model") == std::vector<std::string>{".obj", ".gltf", ".glb"});
    CHECK(tools::assetExtensions("asset", "model_path") == std::vector<std::string>{".obj", ".gltf", ".glb"});
    CHECK(tools::assetExtensions("asset", "sound").empty());

    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::filesystem::path root = makeTree(dir.path().toStdString());
    CHECK(tools::gameRelative(root, root / "models/a.obj").value_or("") == "models/a.obj");
    CHECK_FALSE(tools::gameRelative(root, std::filesystem::path(dir.path().toStdString()).parent_path() / "outside.obj").has_value());

    CHECK(tools::assetExists("", ""));                       // an empty value is fine
    CHECK(tools::assetExists(root, "models/a.obj"));
    CHECK_FALSE(tools::assetExists(root, "models/missing.obj"));
    CHECK_FALSE(tools::assetExists("", "models/a.obj"));     // no game folder: nothing exists

    const std::vector<std::string> model = tools::assetExtensions("model", "model");
    CHECK(tools::listAssets(root, model, "") == std::vector<std::string>{"models/a.obj", "models/b.GLB"});
    CHECK(tools::listAssets(root, model, "b") == std::vector<std::string>{"models/b.GLB"});
    CHECK(tools::listAssets(root, {}, "").size() == 4);      // .git is skipped
}

TEST_CASE("asset field: the picker lists the game folder's files, searches and reports the chosen one") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::filesystem::path root = makeTree(dir.path().toStdString());
    const QString rootQ = QString::fromStdString(root.string());
    ui::AssetPicker picker(rootQ, tools::assetExtensions("model", "model"), "models/b.GLB");
    auto* list = picker.findChild<QListWidget*>("assetList");
    REQUIRE(list);
    CHECK(list->count() == 2);
    REQUIRE(list->currentItem());
    CHECK(list->currentItem()->text() == "models/b.GLB");
    CHECK(picker.chosen() == "models/b.GLB");
    picker.setSearch("a");
    CHECK(list->count() == 1);
    CHECK(list->item(0)->text() == "models/a.obj");
    picker.setSearch("");
    CHECK(list->count() == 2);

    ui::AssetPicker empty("", {}, "");
    auto* err = empty.findChild<QLabel*>("assetError");
    REQUIRE(err);
    CHECK(err->text() == "No game folder is set (Settings)");
    CHECK(empty.findChild<QListWidget*>("assetList")->count() == 0);
}

TEST_CASE("asset field: the details row marks a missing file, the browse button is there and undo restores the value") {
    WithModel f;
    ui::DetailsPanel* p = f.window.details();
    REQUIRE(p);
    auto* browse = p->findChild<QToolButton*>("browse:Model");
    REQUIRE(browse);
    CHECK(browse->toolTip() == "Pick a file from the game folder");
    auto* e = static_cast<QLineEdit*>(p->editor("Model"));
    REQUIRE(e);
    CHECK(e->text() == "models/missing.obj");
    CHECK(e->property("missing").toBool());
    CHECK(e->toolTip() == "File not found in " + QString::fromStdString(f.dir.path().toStdString()));

    // the file appears and the field is set through the widget: the rebuilt field is not missing any more
    writeFile(std::filesystem::path(f.dir.path().toStdString()) / "models/here.obj", "v 0 0 0");
    e->setText("models/here.obj");
    emit e->editingFinished();
    p->refreshNow();
    auto* e2 = static_cast<QLineEdit*>(p->editor("Model"));
    REQUIRE(e2);
    CHECK(e2->text() == "models/here.obj");
    CHECK_FALSE(e2->property("missing").toBool());
    CHECK(e2->toolTip().endsWith("here.obj"));   // the full path under the game folder

    // undo restores the missing value and the mark
    f.window.undo();
    p->refreshNow();
    auto* e3 = static_cast<QLineEdit*>(p->editor("Model"));
    REQUIRE(e3);
    CHECK(e3->text() == "models/missing.obj");
    CHECK(e3->property("missing").toBool());
}

TEST_CASE("asset field: the context menu reveals and opens, both disabled when the file is missing") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::filesystem::path root = makeTree(dir.path().toStdString());
    QLineEdit field;

    QMenu* menu = ui::DetailsPanel::assetContextMenu(&field, QString::fromStdString((root / "models/a.obj").string()));
    REQUIRE(menu);
    QAction* reveal = nullptr;
    QAction* open = nullptr;
    for (QAction* a : menu->actions()) {
        if (a->objectName() == "assetReveal") reveal = a;
        if (a->objectName() == "assetOpen") open = a;
    }
    REQUIRE(reveal);
    REQUIRE(open);
    CHECK(reveal->text() == "Reveal in Explorer");
    CHECK(open->text() == "Open");
    CHECK(reveal->isEnabled());
    CHECK(open->isEnabled());
    delete menu;

    // a missing file: both actions are there but disabled (the menu is never run: no Reveal / Open in the tests)
    QMenu* missing = ui::DetailsPanel::assetContextMenu(&field, QString::fromStdString((root / "models/none.obj").string()));
    REQUIRE(missing);
    bool revealFound = false, openFound = false;
    for (QAction* a : missing->actions()) {
        if (a->objectName() == "assetReveal") { revealFound = true; CHECK_FALSE(a->isEnabled()); }
        if (a->objectName() == "assetOpen") { openFound = true; CHECK_FALSE(a->isEnabled()); }
    }
    CHECK(revealFound);
    CHECK(openFound);
    delete missing;
}

TEST_CASE("asset picker: Play is offered for a sound only") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    for (const char* name : {"a.wav", "b.ogg"}) {
        QFile f(dir.filePath(QString::fromLatin1(name)));
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write("x");
    }
    ui::AssetPicker sound(dir.path(), {"wav", "ogg"}, QStringLiteral("a.wav"));
    auto* play = sound.findChild<QPushButton*>(QStringLiteral("assetPlay"));
    REQUIRE(play);
    CHECK(play->isEnabled());   // never clicked here: the tests stay silent
    ui::AssetPicker other(dir.path(), {"wav", "ogg"}, QStringLiteral("b.ogg"));
    CHECK_FALSE(other.findChild<QPushButton*>(QStringLiteral("assetPlay"))->isEnabled());
}
