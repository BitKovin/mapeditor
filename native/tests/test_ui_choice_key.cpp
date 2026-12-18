// The choice key type (DX.17): a .ent key with <item> options shows a combo box that stores the option's value; a stored value that is
// not one of the options is shown as "<value> (not in the list)", marked, and kept until the user picks an option.
#include <doctest.h>

#include <QComboBox>
#include <QTemporaryDir>

#include <fstream>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "tools/details.h"
#include "tools/entity_edit.h"
#include "ui/details_panel.h"
#include "ui/main_window.h"

using namespace native;

namespace {

ui::Services services() {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    return sv;
}

const char* kChoiceEnt = R"(<classes>
<point name="door_test" color="1 1 1" box="-8 -8 -8 8 8 8">
A test point with a choice key.
    <choice key="lockState" name="Lock" value="open">
        <item name="Open" value="open"/>
        <item name="Locked" value="locked"/>
        <item name="Needs key" value="key"/>
    </choice>
</point>
</classes>
)";

// A window with those definitions and one door_test entity selected; `lock` is its lockState keyvalue (none when empty).
struct WithDoor {
    QTemporaryDir dir;
    ui::MainWindow window;
    explicit WithDoor(const std::string& lock) : window(services()) {
        REQUIRE(dir.isValid());
        const std::string root = dir.path().toStdString();
        {
            std::ofstream out(root + "/entities.ent", std::ios::binary);
            REQUIRE(out.good());
            out << kChoiceEnt;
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
        REQUIRE(ed.addEntity(w));
        core::Entity p;
        p.id = "d";
        p.classname = "door_test";
        if (!lock.empty()) p.keyvalues["lockState"] = lock;
        REQUIRE(ed.addEntity(p));
        const auto v = ed.finish();
        REQUIRE(v);
        window.setDocument(v, true);
        window.selection().select(doc::SelRef::entity("d"));
        window.details()->refreshNow();
    }
    std::string lock() const {
        for (const auto& e : window.document()->entities)
            if (e->typed.id == "d") {
                const auto it = e->typed.keyvalues.find("lockState");
                return it == e->typed.keyvalues.end() ? std::string() : it->second;
            }
        return "<no entity>";
    }
};

} // namespace

TEST_CASE("choice key: the combo lists the option names, stores the value, and one undo restores it") {
    WithDoor f("locked");
    auto* c = qobject_cast<QComboBox*>(f.window.details()->editor("Lock"));
    REQUIRE(c);
    REQUIRE(c->count() == 3);
    CHECK(c->itemText(0) == "Open");
    CHECK(c->itemText(2) == "Needs key");
    CHECK(c->currentText() == "Locked");
    CHECK_FALSE(c->property("missing").toBool());
    c->setCurrentIndex(2);
    emit c->activated(2);
    CHECK(f.lock() == "key");
    f.window.undo();
    CHECK(f.lock() == "locked");
}

TEST_CASE("choice key: a stored value that is not an option is shown as such, marked, and kept until an option is picked") {
    WithDoor f("jammed");
    auto* c = qobject_cast<QComboBox*>(f.window.details()->editor("Lock"));
    REQUIRE(c);
    CHECK(c->count() == 4);
    CHECK(c->currentText() == "jammed (not in the list)");
    CHECK(c->property("missing").toBool());
    CHECK(c->toolTip().contains("not one of the options"));
    f.window.details()->refreshNow();   // rebuilds the rows: the combo is a new widget
    CHECK(f.lock() == "jammed");        // showing it rewrote nothing
    c = qobject_cast<QComboBox*>(f.window.details()->editor("Lock"));
    REQUIRE(c);
    const int locked = c->findData(QStringLiteral("locked"));
    REQUIRE(locked >= 0);
    c->setCurrentIndex(locked);
    emit c->activated(locked);
    CHECK(f.lock() == "locked");
    f.window.details()->refreshNow();
    auto* c2 = qobject_cast<QComboBox*>(f.window.details()->editor("Lock"));
    REQUIRE(c2);
    CHECK(c2->count() == 3);
    CHECK_FALSE(c2->property("missing").toBool());
}

TEST_CASE("choice key: an unset key shows the .ent default option and is not marked") {
    WithDoor f("");
    auto* c = qobject_cast<QComboBox*>(f.window.details()->editor("Lock"));
    REQUIRE(c);
    CHECK(c->currentText() == "Open");
    CHECK_FALSE(c->property("missing").toBool());
}
