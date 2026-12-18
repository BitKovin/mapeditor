// DX.8b: the Graph Picker window -- graphCatalog / filterCatalog over the game folder, the file-name and path helpers, the file
// operations (duplicate with a new id, rename with its script), the GraphPicker dialog itself (rows, search, context menu) and the
// MainWindow work behind it (newGraphFor, useGraph, renameGraph). The dialogs are never exec()d; the tests read the widgets.
#include <doctest.h>

#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTreeWidget>

#include <chrono>
#include <filesystem>
#include <fstream>

#include <rgraph/rgraph.h>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "graph/graph_catalog.h"
#include "graph/graph_info.h"
#include "graph/graph_panel.h"
#include "tools/entity_edit.h"
#include "ui/graph_picker.h"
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

// A valid graph file with two variables (one exposed).
std::string graphText(const std::string& name) {
    rgraph::Document doc;
    doc.name = name;
    doc.variables.push_back({"health", "int32", "", true});
    doc.variables.push_back({"speed", "float", "", false});
    return doc.Save();
}

// A game folder with scripts/a.rgraph.json (2 variables, a newer compiled script), scripts/doors/vault.rgraph.json (no script),
// scripts/.hidden/x.rgraph.json and scripts/notes.json.
std::filesystem::path makeGame(QTemporaryDir& dir) {
    REQUIRE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();
    writeFile(root / "scripts/a.rgraph.json", graphText("a"));
    writeFile(root / "scripts/a.g.rscript", "// compiled");
    std::error_code ec;
    const auto gt = std::filesystem::last_write_time(root / "scripts/a.rgraph.json", ec);
    std::filesystem::last_write_time(root / "scripts/a.g.rscript", gt + std::chrono::seconds(5), ec);   // the script is newer
    writeFile(root / "scripts/doors/vault.rgraph.json", graphText("vault"));
    writeFile(root / "scripts/.hidden/x.rgraph.json", graphText("x"));
    writeFile(root / "scripts/notes.json", "{}");
    return root;
}

// The game's classes of these tests: one logic class with a graph key.
const char* kGraphEnt = R"(<classes>
<point name="logic_graph" color="0.5 0.5 0.5" box="-8 -8 -8 8 8 8">
Logic.
    <graph key="graph" name="Graph" value="" />
</point>
</classes>
)";

// A window with those definitions, the game folder holding scripts/a.rgraph.json and two logic_graph entities ("g1" with the
// targetname "vault", "g2" without) whose `graph` key is `value`.
struct WithGraphs {
    QTemporaryDir dir;
    ui::MainWindow window;
    explicit WithGraphs(const std::string& value) : window(services()) {
        REQUIRE(dir.isValid());
        const std::filesystem::path root = dir.path().toStdString();
        writeFile(root / "entities.ent", kGraphEnt);
        writeFile(root / "scripts/a.rgraph.json", graphText("a"));
        window.setAssetsRoot(root.string());
        window.loadEntityDefinitions();
        REQUIRE(window.entityDefinitions());
        const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
        REQUIRE(r.version);
        doc::VersionEditor ed(r.version);
        core::Entity w;
        w.id = "w";
        w.classname = "worldspawn";
        REQUIRE(ed.addEntity(w));
        core::Entity g1;
        g1.id = "g1";
        g1.classname = "logic_graph";
        g1.keyvalues["targetname"] = "vault";
        g1.keyvalues["graph"] = value;
        REQUIRE(ed.addEntity(g1));
        core::Entity g2;
        g2.id = "g2";
        g2.classname = "logic_graph";
        g2.keyvalues["graph"] = value;
        REQUIRE(ed.addEntity(g2));
        const auto v = ed.finish();
        REQUIRE(v);
        window.setDocument(v, true);
        window.selection().select(doc::SelRef::entity("g1"));
    }
    std::filesystem::path root() const { return dir.path().toStdString(); }
};

// The `graph` keyvalue of the entity `id` ("" when absent).
std::string graphKeyOf(ui::MainWindow& w, const std::string& id) {
    for (const auto& e : w.document()->entities)
        if (e->typed.id == id) {
            const auto it = e->typed.keyvalues.find("graph");
            return it != e->typed.keyvalues.end() ? it->second : std::string();
        }
    return "<no entity>";
}

} // namespace

TEST_CASE("graph picker: the catalog lists the graphs of the scripts folder with state, variables and users") {
    QTemporaryDir dir;
    const std::filesystem::path root = makeGame(dir);
    const auto all = graph::graphCatalog(root, {"scripts/a.rgraph.json", "scripts/a.rgraph.json"});
    REQUIRE(all.size() == 2);   // .hidden and notes.json are not graphs
    CHECK(all[0].rel == "scripts/a.rgraph.json");
    CHECK(all[0].name == "a");
    CHECK(all[0].folder == "scripts");
    CHECK(all[0].info.state == graph::CompileState::Compiled);
    CHECK(all[0].info.variables == 2);
    CHECK(all[0].users == 2);
    CHECK(all[1].rel == "scripts/doors/vault.rgraph.json");
    CHECK(all[1].name == "vault");
    CHECK(all[1].folder == "scripts/doors");
    CHECK(all[1].info.state == graph::CompileState::NotCompiled);
    CHECK(all[1].users == 0);
    const auto doors = graph::filterCatalog(all, "door");
    REQUIRE(doors.size() == 1);
    CHECK(doors[0].rel == "scripts/doors/vault.rgraph.json");
    CHECK(graph::filterCatalog(all, "").size() == 2);
}

TEST_CASE("graph picker: graphFileName makes a file name and uniqueGraphPath avoids existing graphs and scripts") {
    CHECK(graph::graphFileName("Vault Logic!") == "vault_logic");
    CHECK(graph::graphFileName("") == "graph");
    CHECK(graph::graphFileName("Door 1") == "door_1");
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();
    CHECK(graph::uniqueGraphPath(root, "scripts", "a") == "scripts/a.rgraph.json");
    writeFile(root / "scripts/a.rgraph.json", graphText("a"));
    CHECK(graph::uniqueGraphPath(root, "scripts", "a") == "scripts/a_2.rgraph.json");
    writeFile(root / "scripts/a_2.g.rscript", "// only the script");
    CHECK(graph::uniqueGraphPath(root, "scripts", "a") == "scripts/a_3.rgraph.json");
}

TEST_CASE("graph picker: defaultGraphName prefers the targetname, then the map name") {
    CHECK(graph::defaultGraphName("Door 1", "") == "door_1");
    CHECK(graph::defaultGraphName("", "maps/e1m1.map.json") == "e1m1_logic");
    CHECK(graph::defaultGraphName("", "") == "logic");
}

TEST_CASE("graph picker: duplicateGraphFile copies with a new id and renameGraphFiles moves the graph and its script") {
    QTemporaryDir dir;
    const std::filesystem::path root = makeGame(dir);
    std::string err;
    REQUIRE(graph::duplicateGraphFile(root, "scripts/a.rgraph.json", "scripts/a_copy.rgraph.json", &err));
    CHECK(err.empty());
    {
        std::ifstream in(root / "scripts/a_copy.rgraph.json", std::ios::binary);
        REQUIRE(in.good());
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        rgraph::Document doc;
        REQUIRE(rgraph::Document::Load(text, doc, &err));
        rgraph::Document orig;
        std::ifstream oi(root / "scripts/a.rgraph.json", std::ios::binary);
        const std::string otext((std::istreambuf_iterator<char>(oi)), std::istreambuf_iterator<char>());
        REQUIRE(rgraph::Document::Load(otext, orig, &err));
        CHECK(doc.id != orig.id);
        REQUIRE(doc.variables.size() == orig.variables.size());
        CHECK(doc.variables[0].symbol == orig.variables[0].symbol);
    }
    CHECK_FALSE(graph::duplicateGraphFile(root, "scripts/a.rgraph.json", "scripts/a_copy.rgraph.json", &err));
    CHECK_FALSE(err.empty());

    // the rename moves the graph and its compiled script together
    writeFile(root / "scripts/doors/vault.g.rscript", "// compiled");
    err.clear();
    REQUIRE(graph::renameGraphFiles(root, "scripts/doors/vault.rgraph.json", "scripts/doors/safe.rgraph.json", &err));
    CHECK(err.empty());
    std::error_code ec;
    CHECK_FALSE(std::filesystem::exists(root / "scripts/doors/vault.rgraph.json", ec));
    CHECK(std::filesystem::exists(root / "scripts/doors/safe.rgraph.json", ec));
    CHECK(std::filesystem::exists(root / "scripts/doors/safe.g.rscript", ec));
    CHECK_FALSE(std::filesystem::exists(root / "scripts/doors/vault.g.rscript", ec));
    // renaming onto an existing file fails with an error
    CHECK_FALSE(graph::renameGraphFiles(root, "scripts/doors/safe.rgraph.json", "scripts/a.rgraph.json", &err));
    CHECK_FALSE(err.empty());
}

TEST_CASE("graph picker: the dialog lists the catalog, selects the current graph and filters by search") {
    QTemporaryDir dir;
    const std::filesystem::path root = makeGame(dir);
    const auto all = graph::graphCatalog(root, {});
    ui::GraphPicker picker(QString::fromStdString(root.string()), all, QStringLiteral("Choose a graph"),
                           QStringLiteral("scripts/a.rgraph.json"));
    CHECK(picker.rowCount() == 2);
    CHECK(picker.chosen() == QStringLiteral("scripts/a.rgraph.json"));
    CHECK(picker.choice() == ui::GraphPicker::Choice::None);
    auto* list = picker.findChild<QTreeWidget*>("graphList");
    REQUIRE(list);
    CHECK(list->columnCount() == 6);
    auto* preview = picker.findChild<QLabel*>("graphPreview");
    REQUIRE(preview);
    CHECK(preview->text() == QStringLiteral("2 variables (1 exposed) \xC2\xB7 used by 0 entities"));
    picker.setSearch(QStringLiteral("vault"));
    CHECK(picker.rowCount() == 1);
    CHECK(picker.chosen().isEmpty());   // the selected graph is filtered out, so nothing is selected any more
    auto* search = picker.findChild<QLineEdit*>("graphSearch");
    REQUIRE(search);
    auto* use = picker.findChild<QPushButton*>("graphUse");
    REQUIRE(use);
    CHECK(use->isDefault());
    CHECK(picker.findChild<QPushButton*>("graphNew"));
    CHECK(picker.findChild<QPushButton*>("graphOpen"));
}

TEST_CASE("graph picker: the context menu offers Duplicate, Rename and Reveal in Explorer") {
    QTemporaryDir dir;
    const std::filesystem::path root = makeGame(dir);
    const auto all = graph::graphCatalog(root, {});
    ui::GraphPicker picker(QString::fromStdString(root.string()), all, QStringLiteral("Choose a graph"), QString());
    REQUIRE(all.size() == 2);
    QMenu* menu = picker.contextMenuFor(all[1]);
    REQUIRE(menu);
    std::vector<std::string> names;
    for (QAction* a : menu->actions()) names.push_back(a->objectName().toStdString());
    CHECK(names == std::vector<std::string>({"graphDuplicate", "graphRename", "graphReveal"}));
    delete menu;
}

TEST_CASE("graph picker: newGraphFor creates the file, sets the key and one undo removes the key again") {
    WithGraphs f("");
    const auto rel = f.window.newGraphFor("g1", "graph");
    REQUIRE(rel);
    CHECK(*rel == "scripts/vault.rgraph.json");   // the default name comes from the targetname
    std::error_code ec;
    const std::filesystem::path file = f.root() / "scripts/vault.rgraph.json";
    REQUIRE(std::filesystem::exists(file, ec));
    {
        std::ifstream in(file, std::ios::binary);
        REQUIRE(in.good());
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        rgraph::Document doc;
        std::string err;
        REQUIRE(rgraph::Document::Load(text, doc, &err));
        CHECK(err.empty());
    }
    CHECK(graphKeyOf(f.window, "g1") == "scripts/vault.rgraph.json");
    CHECK(f.window.graphPanel()->filePath().endsWith("vault.rgraph.json"));
    f.window.undo();   // the one undo step of "New graph" removes the key again; the file stays
    CHECK(graphKeyOf(f.window, "g1") == "");
    CHECK(std::filesystem::exists(file, ec));
}

TEST_CASE("graph picker: useGraph sets another path as one undo step") {
    WithGraphs f("");
    REQUIRE(f.window.newGraphFor("g1", "graph"));
    REQUIRE(f.window.useGraph("g1", "graph", "scripts/a.rgraph.json"));
    CHECK(graphKeyOf(f.window, "g1") == "scripts/a.rgraph.json");
    f.window.undo();
    CHECK(graphKeyOf(f.window, "g1") == "scripts/vault.rgraph.json");   // back to the new graph, not to empty
}

TEST_CASE("graph picker: renameGraph moves the file and every entity that names it in one undo step") {
    WithGraphs f("scripts/a.rgraph.json");
    REQUIRE(graphKeyOf(f.window, "g2") == "scripts/a.rgraph.json");
    REQUIRE(f.window.renameGraph("scripts/a.rgraph.json", "b"));
    std::error_code ec;
    CHECK_FALSE(std::filesystem::exists(f.root() / "scripts/a.rgraph.json", ec));
    CHECK(std::filesystem::exists(f.root() / "scripts/b.rgraph.json", ec));
    CHECK(graphKeyOf(f.window, "g1") == "scripts/b.rgraph.json");
    CHECK(graphKeyOf(f.window, "g2") == "scripts/b.rgraph.json");
    f.window.undo();   // the one undo step of "Rename graph" puts both keys back (the file itself stays renamed)
    CHECK(graphKeyOf(f.window, "g1") == "scripts/a.rgraph.json");
    CHECK(graphKeyOf(f.window, "g2") == "scripts/a.rgraph.json");
}

TEST_CASE("graph picker: renaming the graph the editor has open reopens it from the new path, so a later save does not bring the old file back") {
    WithGraphs f("scripts/a.rgraph.json");
    REQUIRE(f.window.openGraph("scripts/a.rgraph.json"));
    REQUIRE(f.window.graphPanel()->filePath().endsWith(QStringLiteral("a.rgraph.json")));
    REQUIRE(f.window.renameGraph("scripts/a.rgraph.json", "b"));
    CHECK(f.window.graphPanel()->filePath().endsWith(QStringLiteral("b.rgraph.json")));
    QString err;
    REQUIRE(f.window.graphPanel()->saveFile(f.window.graphPanel()->filePath(), &err));
    std::error_code ec;
    CHECK_FALSE(std::filesystem::exists(f.root() / "scripts/a.rgraph.json", ec));
}
