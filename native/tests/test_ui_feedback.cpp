// DX.15b + DX.5: no action is silent (a refused key and a run that changed nothing say why), results that are not in the picture toast, errors stay.
#include <doctest.h>

#include <QApplication>
#include <QStatusBar>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "tools/brush_edit.h"
#include "tools/status_text.h"
#include "ui/app_actions.h"
#include "ui/main_window.h"
#include "ui/messages_panel.h"
#include "ui/status_bar.h"

using namespace native;
using doc::SelRef;

namespace {

ui::Services services() {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    return sv;
}

struct Fixture {
    ui::MainWindow window;
    Fixture() : window(services()) {
        const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
        REQUIRE(r.version);
        doc::VersionEditor ed(r.version);
        core::Entity w;
        w.id = "w";
        w.classname = "worldspawn";
        w.brushes.push_back(core::Brush::makeBox("a", {0, 0, 0}, {1, 1, 1}, "dev/grey"));
        REQUIRE(ed.addEntity(w));
        window.setDocument(ed.finish(), true);
    }
    bool key(const std::string& name, uint8_t mods = 0) {
        window.router().contexts().set({"window:main", "area:viewport", "view:perspective", "view:fly", "tool:select"});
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
    QString last() const { return window.toasts().isEmpty() ? QString() : window.toasts().back(); }
};

} // namespace

TEST_CASE("feedback: a key whose action cannot run says why") {
    Fixture f;
    CHECK(f.window.toasts().isEmpty());
    CHECK_FALSE(f.key("Delete"));
    CHECK(f.last().contains(QStringLiteral("nothing selected")));
    CHECK_FALSE(f.key("Z", actions::kCtrl));
    CHECK(f.last() == QStringLiteral("Undo: nothing to undo"));
}

TEST_CASE("feedback: an action that changes something is quiet, one that changes nothing says so") {
    Fixture f;
    f.window.selection().select(SelRef::brush("w", "a"));
    const int before = f.window.toastsPosted();
    CHECK(f.window.runAction("edit.select_none"));   // the selection changes: the picture is the answer
    CHECK(f.window.toastsPosted() == before);
    f.window.selection().select(SelRef::brush("w", "a"));
    CHECK(f.window.runAction("edit.select_expand"));   // a world brush has no brush entity to expand to
    CHECK(f.window.toastsPosted() == before + 1);
    CHECK_FALSE(f.last().isEmpty());
    // a mode chosen again is not worth a word
    const int count = f.window.toastsPosted();
    CHECK(f.window.runAction("tool.set", {{"tool", "select"}}));
    CHECK(f.window.toastsPosted() == count);
}

TEST_CASE("feedback: copy, undo and the grid always toast; a refusal from an edit stays as an error") {
    Fixture f;
    f.window.selection().select(SelRef::brush("w", "a"));
    CHECK(f.window.runAction("edit.copy"));
    CHECK(f.last().contains(QStringLiteral("Cop")));
    CHECK(f.window.runAction("edit.duplicate"));
    const int count = f.window.toastsPosted();
    CHECK(f.window.runAction("edit.undo"));
    CHECK(f.window.toastsPosted() == count + 1);
    CHECK(f.last().startsWith(QStringLiteral("Undo ")));
    f.window.selection().select(SelRef::brush("w", "a"));
    CHECK_FALSE(f.window.hollowSelected(5));   // thicker than the brush
    CHECK(f.window.toastsPosted() == count + 2);
}

TEST_CASE("feedback: the status message an action did not replace stays; the pointer's coordinates read world and snapped") {
    Fixture f;
    f.window.statusBar()->showMessage(QStringLiteral("hello"));
    CHECK(f.window.runAction("tool.set", {{"tool", "select"}}));   // says nothing
    CHECK(f.window.statusBar()->currentMessage() == QStringLiteral("hello"));
    CHECK(tools::coordsText({12.48, 0, -3.02}, 0.5) == std::string("12.48 0 -3.02  \xe2\x86\x92  12.5 0 -3"));
    CHECK(tools::coordsText({1, 0, 2}, 0.5) == "1 0 2");
    CHECK(tools::coordsText({1.26, 0, 2}, 0) == "1.26 0 2");
}

TEST_CASE("map problems: listed in Messages and counted in the status bar; a click selects what the line is about") {
    Fixture f;
    f.window.runMapCheck();
    CHECK(f.window.problems().empty());
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    doc::VersionEditor ed(r.version);
    core::Entity w;
    w.id = "w";
    w.classname = "worldspawn";
    w.brushes.push_back(core::Brush::makeBox("a", {0, 0, 0}, {1, 1, 1}, "dev/grey"));
    REQUIRE(ed.addEntity(w));
    core::Entity l;
    l.id = "l";
    l.classname = "light";
    l.keyvalues["target"] = "nobody";
    l.origin = {0.5, 0.5, 0.5};
    REQUIRE(ed.addEntity(l));
    f.window.setDocument(ed.finish(), true);
    f.window.runMapCheck();
    REQUIRE(f.window.problems().size() == 1);
    CHECK(f.window.problems()[0].rule == "reference");
    REQUIRE(f.window.messagesPanel());
    CHECK(f.window.messagesPanel()->problemTexts().size() == 1);
    CHECK(f.window.selectProblem(0));
    REQUIRE(f.window.selection().items().size() == 1);
    CHECK(f.window.selection().items()[0].entityId == "l");
    CHECK_FALSE(f.window.selectProblem(9));
}
