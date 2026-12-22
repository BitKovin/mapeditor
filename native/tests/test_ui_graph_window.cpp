// DX.8c: the graph editor as its own window -- openGraph floats the Graph dock by default and the floating window gets a
// minimize button, "graph/docked" remembers the user's choice (setGraphDocked and the view.graph.dock action), the dock title
// names the open graph, and "Place in level" becomes "Assign to selected" while one logic_graph entity is selected.
#include <doctest.h>

#include <DockContainerWidget.h>
#include <DockWidget.h>
#include <FloatingDockContainer.h>

#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QWindow>

#include <filesystem>
#include <fstream>
#include <memory>

#include <rgraph/rgraph.h>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "graph/graph_panel.h"
#include "ui/graph_window.h"
#include "ui/main_window.h"

using namespace native;

namespace {

ui::Services services(QSettings* settings) {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    sv.settings = settings;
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

// A valid graph file.
std::string graphText(const std::string& name) {
    rgraph::Document doc;
    doc.name = name;
    doc.variables.push_back({"health", "int32", "", true});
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

// A window with those definitions, a game folder holding scripts/a.rgraph.json and scripts/mission.rgraph.json, and two
// logic_graph entities ("g1" whose `graph` key is "scripts/old.rgraph.json", "g2" without one). Nothing is selected.
struct Fixture {
    QTemporaryDir dir;
    std::unique_ptr<QSettings> settings;
    std::unique_ptr<ui::MainWindow> window;
    Fixture() {
        REQUIRE(dir.isValid());
        settings = std::make_unique<QSettings>(dir.path() + "/test.ini", QSettings::IniFormat);
        window = std::make_unique<ui::MainWindow>(services(settings.get()));
        const std::filesystem::path root = dir.path().toStdString();
        writeFile(root / "entities.ent", kGraphEnt);
        writeFile(root / "scripts/a.rgraph.json", graphText("a"));
        writeFile(root / "scripts/mission.rgraph.json", graphText("mission"));
        window->setAssetsRoot(root.string());
        window->loadEntityDefinitions();
        REQUIRE(window->entityDefinitions());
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
        g1.keyvalues["graph"] = "scripts/old.rgraph.json";
        REQUIRE(ed.addEntity(g1));
        core::Entity g2;
        g2.id = "g2";
        g2.classname = "logic_graph";
        REQUIRE(ed.addEntity(g2));
        const auto v = ed.finish();
        REQUIRE(v);
        window->setDocument(v, true);
    }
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

QPushButton* button(ui::MainWindow& w, const char* objectName) {
    return w.graphPanel()->findChild<QPushButton*>(QString::fromLatin1(objectName));
}

} // namespace

TEST_CASE("graph window: openGraph floats the graph dock by default and the floating window has a minimize button") {
    Fixture f;
    REQUIRE(f.window->openGraph("scripts/a.rgraph.json"));
    CHECK_FALSE(f.window->graphDocked());
    ads::CDockWidget* dock = f.window->graphDock();
    REQUIRE(dock->isFloating());
    ads::CFloatingDockContainer* box = dock->floatingDockContainer();
    REQUIRE(box);
    CHECK(box->windowFlags().testFlag(Qt::WindowMinimizeButtonHint));
}

TEST_CASE("graph window: setGraphDocked docks and remembers; closing and opening again keeps the choice") {
    Fixture f;
    REQUIRE(f.window->openGraph("scripts/a.rgraph.json"));
    f.window->setGraphDocked(true);
    CHECK(f.window->graphDocked());
    CHECK(f.window->settings()->value("graph/docked").toBool());
    CHECK_FALSE(f.window->graphDock()->isFloating());
    f.window->graphDock()->toggleView(false);
    f.window->graphDock()->toggleView(true);
    CHECK(f.window->graphDocked());
    CHECK_FALSE(f.window->graphDock()->isFloating());
    f.window->setGraphDocked(false);
    CHECK_FALSE(f.window->graphDocked());
    CHECK(f.window->graphDock()->isFloating());
    ads::CFloatingDockContainer* box = f.window->graphDock()->floatingDockContainer();
    REQUIRE(box);
    CHECK(box->windowFlags().testFlag(Qt::WindowMinimizeButtonHint));
}

TEST_CASE("graph window: the view.graph.dock action toggles and the dockButton text follows the state") {
    Fixture f;
    REQUIRE(f.window->openGraph("scripts/a.rgraph.json"));
    QPushButton* btn = button(*f.window, "dockButton");
    REQUIRE(btn);
    CHECK_FALSE(btn->isHidden());   // the host attached setDocked
    CHECK(btn->text() == "Dock");   // floating
    CHECK(f.window->runAction("view.graph.dock"));
    CHECK(f.window->graphDocked());
    CHECK(f.window->graphDock()->isFloating() == false);
    CHECK(btn->text() == "Float");
    CHECK(f.window->runAction("view.graph.dock"));
    CHECK_FALSE(f.window->graphDocked());
    CHECK(f.window->graphDock()->isFloating());
    CHECK(btn->text() == "Dock");
}

TEST_CASE("graph window: the dock title names the open graph") {
    Fixture f;
    REQUIRE(f.window->openGraph("scripts/mission.rgraph.json"));
    const QString title = f.window->graphDock()->windowTitle();
    CHECK(title.startsWith("Graph"));
    CHECK(title.contains("mission"));
}

TEST_CASE("graph window: one logic_graph selected turns Place in level into Assign to selected") {
    Fixture f;
    REQUIRE(f.window->openGraph("scripts/a.rgraph.json"));
    QPushButton* btn = button(*f.window, "placeButton");
    REQUIRE(btn);
    CHECK(btn->text() == "Place in level");   // nothing selected
    f.window->selection().select(doc::SelRef::entity("g1"));
    CHECK(btn->text() == "Assign to selected");
    CHECK(btn->toolTip() == "Save the graph and make the selected logic_graph run it");
    btn->click();
    CHECK(graphKeyOf(*f.window, "g1") == "scripts/a.rgraph.json");
    f.window->undo();   // the one undo step "Assign graph" puts the old value back
    CHECK(graphKeyOf(*f.window, "g1") == "scripts/old.rgraph.json");
}

TEST_CASE("graph window: becoming an application window does not recreate or hide it (GB.3)") {
    QWidget top;
    top.resize(300, 200);
    top.show();
    const WId before = top.winId();
    const QWindow* handle = top.windowHandle();
    ui::makeStandaloneWindow(&top);
    CHECK(top.winId() == before);
    CHECK(top.windowHandle() == handle);
    CHECK(top.isVisible());
    CHECK(top.windowFlags().testFlag(Qt::WindowMinimizeButtonHint));
}

TEST_CASE("graph window: it floats at the saved size, and closing the docked tab keeps that size") {
    Fixture f;
    const QString key = QStringLiteral("graph/windowSize");
    f.settings->setValue(key, QSize(1400, 650));
    REQUIRE(f.window->openGraph("scripts/a.rgraph.json"));
    auto* box = f.window->graphDock()->floatingDockContainer();
    REQUIRE(box);
    CHECK(box->size() == QSize(1400, 650));   // not the size of the tab it came from

    f.settings->setValue(key, QSize(1300, 640));
    f.window->setGraphDocked(true);
    f.settings->setValue(key, QSize(1400, 650));
    f.window->graphDock()->toggleView(false);
    CHECK(f.settings->value(key).toSize() == QSize(1400, 650));
}
