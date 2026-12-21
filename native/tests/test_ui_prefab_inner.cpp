// DX.18b in the window: the Outliner opens an instance, a row inside selects that entity, Details edits it, Esc steps out, Delete removes it
// from this instance only.
#include <doctest.h>

#include <QApplication>
#include <QLineEdit>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "tools/prefab_inner.h"
#include "ui/details_panel.h"
#include "ui/main_window.h"
#include "ui/outliner_panel.h"

using namespace native;

TEST_CASE("prefab inner: selecting, editing and deleting inside an instance from the panels") {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    ui::MainWindow window(sv);
    core::Document prefab;
    core::Entity lamp;
    lamp.id = "p";
    lamp.classname = "light_point";
    lamp.origin = {1, 0, 0};
    lamp.keyvalues["targetname"] = "lamp";
    prefab.entities.push_back(lamp);
    window.prefabLibrary().setMemory("lamp.map.json", prefab);

    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::PrefabInstance i;
    i.id = "i";
    i.file = "lamp.map.json";
    i.origin = {5, 0, 0};
    REQUIRE(ed.addInstance(i));
    window.setDocument(ed.finish(), true);
    QApplication::processEvents();

    ui::OutlinerPanel* outliner = window.outliner();
    REQUIRE(outliner);
    outliner->refreshNow();
    outliner->clickFold("i:i");
    outliner->clickRow("x:i/p");
    const doc::SelRef inner = tools::innerRef("i", "p");
    REQUIRE(window.selection().primary());
    CHECK(*window.selection().primary() == inner);
    CHECK(window.canStartTransform());   // a point entity inside has a gizmo

    window.details()->refreshNow();
    CHECK(window.details()->form().mode == tools::DetailsForm::Mode::Inside);
    auto* name = qobject_cast<QLineEdit*>(window.details()->editor(QStringLiteral("targetname")));
    REQUIRE(name);
    CHECK(name->text() == QStringLiteral("lamp"));
    name->setText(QStringLiteral("porch"));
    emit name->editingFinished();
    CHECK(window.document()->instances[0]->typed.overrides.at("p").keyvalues.at("targetname") == "porch");

    CHECK(window.runAction("edit.select_none"));   // one step out
    CHECK(*window.selection().primary() == doc::SelRef::instance("i"));

    window.selection().select(inner);
    CHECK(window.deleteSelected());
    CHECK(window.document()->instances.size() == 1);
    CHECK(window.document()->instances[0]->typed.overrides.at("p").deleted);
}
