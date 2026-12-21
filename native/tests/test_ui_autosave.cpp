// DX.9: a map with unsaved changes is written beside the settings; a newer autosave is offered back with buttons, once, and never over newer work unasked.
#include <doctest.h>

#include <QCoreApplication>
#include <QTemporaryDir>

#include <filesystem>
#include <fstream>

#include "doc/edit.h"
#include "doc/io.h"
#include "ui/main_window.h"

using namespace native;
namespace fs = std::filesystem;

namespace {

ui::Services services(const QTemporaryDir& dir) {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    sv.assetsRoot = dir.path().toStdString();
    sv.autosaveDir = dir.path().toStdString() + "/autosave";
    return sv;
}

// An untitled map with one box, unsaved.
void setBox(ui::MainWindow& window, const char* brushId) {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::Entity w;
    w.id = "w";
    w.classname = "worldspawn";
    w.brushes.push_back(core::Brush::makeBox(brushId, {0, 0, 0}, {1, 1, 1}, "dev/grey"));
    REQUIRE(ed.addEntity(w));
    window.setDocument(ed.finish(), false);
}

} // namespace

TEST_CASE("autosave: unsaved changes are written and offered back") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const fs::path file = fs::path(dir.path().toStdString()) / "autosave" / "untitled.autosave.json";
    {
        ui::MainWindow window(services(dir));
        CHECK_FALSE(window.offerRecovery({}, {}));
        setBox(window, "kept");
        REQUIRE(window.isDirty());
        CHECK(window.autosaveNow(true));
        CHECK(fs::is_regular_file(file));
        CHECK_FALSE(window.autosaveNow(true));   // nothing new since
    }
    ui::MainWindow window(services(dir));
    REQUIRE(window.offerRecovery({}, {}));
    CHECK(window.toasts().back().contains(QStringLiteral("autosave")));
    REQUIRE(window.chooseToast(QStringLiteral("Recover")));
    REQUIRE(window.document());
    CHECK(window.isDirty());
    const doc::LoadResult back = doc::loadDocumentFile(file, {});
    REQUIRE(back.version);
    CHECK(window.document()->entities.size() == back.version->entities.size());
    CHECK_FALSE(window.chooseToast(QStringLiteral("Recover")));   // asked once
}

TEST_CASE("autosave: an unanswered offer is not overwritten, Discard removes it") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const fs::path file = fs::path(dir.path().toStdString()) / "autosave" / "untitled.autosave.json";
    ui::MainWindow window(services(dir));
    setBox(window, "first");
    REQUIRE(window.autosaveNow(true));
    REQUIRE(window.offerRecovery({}, {}));
    setBox(window, "second");
    CHECK_FALSE(window.autosaveNow(true));
    REQUIRE(window.chooseToast(QStringLiteral("Discard")));
    CHECK_FALSE(fs::exists(file));
    CHECK(window.autosaveNow(true));
}

TEST_CASE("autosave: saving removes it, and a map saved later than its autosave offers nothing") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    ui::MainWindow window(services(dir));
    setBox(window, "a");
    REQUIRE(window.autosaveNow(true));
    const fs::path untitled = window.autosaveFileFor({});
    const fs::path named = window.autosaveFileFor("maps/one.map.json");
    CHECK(named != window.autosaveFileFor("other/one.map.json"));
    fs::create_directories(fs::path(dir.path().toStdString()) / "maps");
    window.saveDocumentAs("maps/one.map.json");
    CHECK_FALSE(window.isDirty());
    CHECK_FALSE(fs::exists(untitled));
    CHECK_FALSE(fs::exists(named));
    CHECK_FALSE(window.autosaveNow(true));   // a saved map needs none

    std::ofstream(named) << "{}";
    const fs::path map = fs::path(dir.path().toStdString()) / "maps" / "one.map.json";
    fs::last_write_time(named, fs::last_write_time(map) - std::chrono::hours(1));
    CHECK_FALSE(window.offerRecovery("maps/one.map.json", map.generic_string()));
}

TEST_CASE("files: saving keeps the old file as .bak, revert reads the saved file again") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const fs::path file = fs::path(dir.path().toStdString()) / "m.map.json";
    ui::MainWindow window(services(dir));
    CHECK_FALSE(window.revertToSaved());   // nothing to read
    setBox(window, "one");
    const auto settle = [&] {
        for (int i = 0; i < 2000 && window.busy(); ++i) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QCoreApplication::processEvents();
    };
    window.saveDocumentAs("m.map.json");
    settle();
    REQUIRE(fs::is_regular_file(file));
    CHECK_FALSE(fs::is_regular_file(fs::path(file.string() + ".bak")));   // there was nothing before
    window.saveDocument();
    settle();
    CHECK(fs::is_regular_file(fs::path(file.string() + ".bak")));

    window.setConfirmHandler([](const QString&, const QString&) { return true; });
    window.selection().select(doc::SelRef::brush("w", "one"));
    REQUIRE(window.deleteSelected());
    REQUIRE(window.isDirty());
    CHECK(window.revertToSaved());
    settle();
    CHECK_FALSE(window.isDirty());
    CHECK(window.document()->findBrush("w", "one") >= 0);
}
