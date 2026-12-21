// PG.14: named layout presets: save, apply, delete (the dock arrangement and its visibility).
#include <doctest.h>

#include <QSettings>
#include <QTemporaryDir>

#include <DockManager.h>
#include <DockWidget.h>

#include "ui/main_window.h"

using namespace native;

TEST_CASE("layout presets: saved under a name, applied again, deleted") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QSettings settings(dir.filePath("s.ini"), QSettings::IniFormat);
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    sv.settings = &settings;
    ui::MainWindow window(sv);
    CHECK(window.layoutPresets().empty());
    CHECK(window.saveLayoutPreset("all"));
    CHECK(window.layoutPresets() == std::vector<std::string>{"all"});
    ads::CDockWidget* place = window.dockManager()->findDockWidget(QStringLiteral("placeDock"));
    REQUIRE(place);
    place->toggleView(false);
    CHECK(place->isClosed());
    CHECK(window.saveLayoutPreset("no place"));
    CHECK(window.applyLayoutPreset("all"));
    CHECK_FALSE(place->isClosed());
    CHECK(window.applyLayoutPreset("no place"));
    CHECK(place->isClosed());
    CHECK_FALSE(window.applyLayoutPreset("nothing of that name"));
    CHECK(window.deleteLayoutPreset("all"));
    CHECK_FALSE(window.deleteLayoutPreset("all"));
    CHECK(window.layoutPresets() == std::vector<std::string>{"no place"});
    CHECK_FALSE(window.saveLayoutPreset(""));
}
