// The Graph dock inside the real main window (native_gui_tests): it docks, takes the editor's theme and edits a graph.
#include <doctest.h>

#include <DockWidget.h>
#include <FloatingDockContainer.h>

#include <QImage>
#include <QTemporaryDir>

#include "base/jobs.h"
#include "graph/graph_panel.h"
#include "gui_support.h"
#include "ui/main_window.h"

using namespace native;
using namespace guitest;

TEST_CASE("Graph dock lives in the main window and edits a graph" * doctest::test_suite("gpu")) {
    App app;
    if (!app.ok) return;
    base::JobPool pool(2);
    QTemporaryDir dir;
    ui::Services sv = app.services();
    sv.jobs = &pool;
    sv.assetsRoot = dir.path().toStdString();
    ui::MainWindow window(sv);
    window.resize(1200, 760);
    window.show();
    REQUIRE(waitUntil([&] { return allReady(window); }));
    REQUIRE(window.graphPanel());
    REQUIRE(window.graphDock());
    window.graphDock()->toggleView(true);
    window.graphDock()->raise();
    pumpFor(200);
    CHECK(window.graphDock()->isFloating());   // opened from the narrow right column: it floats as a large window
    graph::GraphPanel& panel = *window.graphPanel();
    const QString start = panel.addNode("event.start");
    const QString branch = panel.addNode("flow.branch");
    REQUIRE(!start.isEmpty());
    REQUIRE(!branch.isEmpty());
    CHECK(panel.connectPins(start, "Then", branch, "In"));
    panel.regenerateNow();
    CHECK(panel.generated().ok);
    pumpFor(300);
    const QImage shot = panel.grab().toImage();
    REQUIRE(!shot.isNull());
    if (const QByteArray out = qgetenv("GRAPH_DOCK_SHOT"); !out.isEmpty()) { window.grab().save(QString::fromUtf8(out)); if (auto* box = window.graphDock()->floatingDockContainer()) box->grab().save(QString::fromUtf8(out) + ".float.png"); shot.save(QString::fromUtf8(out) + ".panel.png"); }
    // the canvas follows the editor: a dark area dominates the picture, no white page
    int dark = 0, total = 0;
    for (int y = 0; y < shot.height(); y += 8)
        for (int x = 0; x < shot.width(); x += 8) {
            const QColor c = shot.pixelColor(x, y);
            ++total;
            if (c.lightness() < 90) ++dark;
        }
    CHECK(dark * 100 > total * 40);
    // grouping through the panel
    panel.selectNode(branch);
    CHECK(panel.groupSelection());
    panel.regenerateNow();
    CHECK(panel.generated().ok);
    CHECK(panel.ungroupSelection());
}
