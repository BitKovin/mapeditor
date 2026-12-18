// DX.8a: the `graph` key type: FieldKind::Graph and the Graph row of the Details panel (Choose… / Open and the status line),
// the suffix matching of listAssets that lets ".rgraph.json" through, graphInfo / graphStatusText, and MainWindow::openGraph.
// The dialogs are never exec()d; the tests read the widgets the panel built.
#include <doctest.h>

#include <QLabel>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QToolButton>

#include <chrono>
#include <filesystem>
#include <fstream>

#include <rgraph/rgraph.h>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "graph/graph_info.h"
#include "graph/graph_panel.h"
#include "tools/asset_picker_model.h"
#include "tools/details.h"
#include "tools/properties.h"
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

// A valid graph file with two variables (one exposed).
std::string graphText() {
    rgraph::Document doc;
    doc.name = "a";
    doc.variables.push_back({"health", "int32", "", true});
    doc.variables.push_back({"speed", "float", "", false});
    return doc.Save();
}

// The game's classes of these tests: one logic class with a graph key.
const char* kGraphEnt = R"(<classes>
<point name="logic_graph" color="0.5 0.5 0.5" box="-8 -8 -8 8 8 8">
Logic.
    <graph key="graph" name="Graph" value="" />
</point>
</classes>
)";

// A window with those definitions, the game folder holding scripts/a.rgraph.json (and its compiled script) and one logic_graph
// entity selected whose `graph` key is `value`.
struct WithGraph {
    QTemporaryDir dir;
    ui::MainWindow window;
    explicit WithGraph(const std::string& value) : window(services()) {
        REQUIRE(dir.isValid());
        const std::filesystem::path root = dir.path().toStdString();
        writeFile(root / "entities.ent", kGraphEnt);
        writeFile(root / "scripts/a.rgraph.json", graphText());
        writeFile(root / "scripts/a.g.rscript", "// compiled");
        std::error_code ec;
        const auto gt = std::filesystem::last_write_time(root / "scripts/a.rgraph.json", ec);
        std::filesystem::last_write_time(root / "scripts/a.g.rscript", gt + std::chrono::seconds(5), ec);   // the script is newer
        window.setAssetsRoot(root.string());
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
        core::Entity g;
        g.id = "g1";
        g.classname = "logic_graph";
        g.keyvalues["graph"] = value;
        REQUIRE(ed.addEntity(g));
        const auto v = ed.finish();
        REQUIRE(v);
        window.setDocument(v, true);
        window.selection().select(doc::SelRef::entity("g1"));
        window.details()->refreshNow();
    }
};

} // namespace

TEST_CASE("graph key: the graph type maps to FieldKind::Graph and the other types are unchanged") {
    CHECK(tools::fieldKind("graph", false) == tools::FieldKind::Graph);
    CHECK(tools::fieldKind("asset", false) == tools::FieldKind::Asset);
    CHECK(tools::fieldKind("model", false) == tools::FieldKind::Asset);
    CHECK(tools::fieldKind("string", false) == tools::FieldKind::Text);
}

TEST_CASE("graph key: listAssets matches the extensions as suffixes of the file name") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();
    writeFile(root / "scripts/a.rgraph.json", graphText());
    writeFile(root / "scripts/a.g.rscript", "// compiled");
    writeFile(root / "scripts/b.json", "{}");
    writeFile(root / "m/x.OBJ", "v 0 0 0");
    CHECK(tools::listAssets(root, {".rgraph.json"}, "") == std::vector<std::string>{"scripts/a.rgraph.json"});
    CHECK(tools::listAssets(root, {".obj"}, "") == std::vector<std::string>{"m/x.OBJ"});   // the case-insensitive suffix still works
}

TEST_CASE("graph key: graphInfo reports the compile state and graphStatusText the status line") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::filesystem::path root = dir.path().toStdString();
    writeFile(root / "scripts/a.rgraph.json", graphText());

    graph::GraphInfo info = graph::graphInfo(root, "scripts/a.rgraph.json");
    CHECK(info.state == graph::CompileState::NotCompiled);
    CHECK(info.variables == 2);
    CHECK(info.exposed == 1);
    CHECK(graph::graphStatusText(info, 1) == "not compiled");

    writeFile(root / "scripts/a.g.rscript", "// compiled");
    std::error_code ec;
    const auto gt = std::filesystem::last_write_time(root / "scripts/a.rgraph.json", ec);
    std::filesystem::last_write_time(root / "scripts/a.g.rscript", gt + std::chrono::seconds(5), ec);
    info = graph::graphInfo(root, "scripts/a.rgraph.json");
    CHECK(info.state == graph::CompileState::Compiled);
    CHECK(info.variables == 2);
    CHECK(graph::graphStatusText(info, 1) == "compiled \xC2\xB7 2 variables \xC2\xB7 used by 1 entity");
    CHECK(graph::graphUsers({"scripts/a.rgraph.json", "scripts/x.rgraph.json", "scripts/a.rgraph.json"}, "scripts/a.rgraph.json") == 2);

    std::filesystem::last_write_time(root / "scripts/a.g.rscript", gt - std::chrono::seconds(5), ec);   // the script is older than the graph
    CHECK(graph::graphInfo(root, "scripts/a.rgraph.json").state == graph::CompileState::OutOfDate);
    CHECK(graph::graphStatusText(graph::graphInfo(root, "scripts/a.rgraph.json"), 0) == "out of date");

    writeFile(root / "scripts/bad.rgraph.json", "this is not a graph");
    const graph::GraphInfo broken = graph::graphInfo(root, "scripts/bad.rgraph.json");
    CHECK(broken.state == graph::CompileState::Broken);
    CHECK_FALSE(broken.error.empty());
    CHECK(graph::graphStatusText(broken, 0).rfind("cannot be read: ", 0) == 0);

    const graph::GraphInfo missing = graph::graphInfo(root, "scripts/none.rgraph.json");
    CHECK(missing.state == graph::CompileState::Missing);
    CHECK(graph::graphStatusText(missing, 0) == "file not found");

    graph::GraphInfo one;   // the singular forms
    one.state = graph::CompileState::Compiled;
    one.variables = 1;
    CHECK(graph::graphStatusText(one, 0) == "compiled \xC2\xB7 1 variable \xC2\xB7 not used");
}

TEST_CASE("graph key: the Details row has Choose…, Open and the status line under the field") {
    WithGraph f("scripts/a.rgraph.json");
    auto* row = f.window.details()->findChild<QLineEdit*>("row:Graph");
    REQUIRE(row);
    CHECK(row->text().toStdString() == "scripts/a.rgraph.json");
    auto* choose = f.window.details()->findChild<QToolButton*>("choose:Graph");
    REQUIRE(choose);
    auto* open = f.window.details()->findChild<QToolButton*>("open:Graph");
    REQUIRE(open);
    CHECK(open->isEnabled());   // the file exists
    auto* status = f.window.details()->findChild<QLabel*>("graphStatus:Graph");
    REQUIRE(status);
    CHECK(status->text().toStdString().find("variables") != std::string::npos);
    CHECK(status->text().toStdString().find("used by 1 entity") != std::string::npos);
}

TEST_CASE("graph key: an empty graph value disables Open and marks the field as needing a graph") {
    WithGraph f("");
    auto* row = f.window.details()->findChild<QLineEdit*>("row:Graph");
    REQUIRE(row);
    CHECK(row->text().isEmpty());
    CHECK(row->property("needsGraph").toBool());
    auto* open = f.window.details()->findChild<QToolButton*>("open:Graph");
    REQUIRE(open);
    CHECK_FALSE(open->isEnabled());
    auto* status = f.window.details()->findChild<QLabel*>("graphStatus:Graph");
    REQUIRE(status);
    CHECK(status->text().toStdString().find("No graph chosen") == 0u);
}

TEST_CASE("graph key: openGraph opens the file in the graph panel and refuses a missing one") {
    WithGraph f("scripts/a.rgraph.json");
    CHECK(f.window.openGraph("scripts/a.rgraph.json"));
    REQUIRE(f.window.graphPanel());
    CHECK(f.window.graphPanel()->filePath().endsWith("a.rgraph.json"));
    CHECK_FALSE(f.window.openGraph("scripts/missing.rgraph.json"));
}
