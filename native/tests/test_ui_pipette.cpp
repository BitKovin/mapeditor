// PG.7: the reference pipette of the Details panel: the next click on an entity becomes the target; Esc, the world and a selection change are handled.
#include <doctest.h>

#include <QTemporaryDir>
#include <QToolButton>

#include <fstream>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "render/picking.h"
#include "ui/details_panel.h"
#include "ui/main_window.h"

using namespace native;

namespace {

ui::Services services() {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    return sv;
}

const char* kButtonEnt = R"(<classes>
<point name="button_test" color="1 1 1" box="-8 -8 -8 8 8 8">
A test point that targets another.
    <target key="target" name="Target">What it triggers.</target>
</point>
</classes>
)";

struct WithButton {
    QTemporaryDir dir;
    ui::MainWindow window;
    WithButton() : window(services()) {
        REQUIRE(dir.isValid());
        const std::string root = dir.path().toStdString();
        {
            std::ofstream out(root + "/entities.ent", std::ios::binary);
            REQUIRE(out.good());
            out << kButtonEnt;
        }
        window.setAssetsRoot(root);
        window.loadEntityDefinitions();
        const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
        REQUIRE(r.version);
        doc::VersionEditor ed(r.version);
        core::Entity w;
        w.id = "w";
        w.classname = "worldspawn";
        REQUIRE(ed.addEntity(w));
        for (const char* id : {"a", "b"}) {
            core::Entity p;
            p.id = id;
            p.classname = "button_test";
            REQUIRE(ed.addEntity(p));
        }
        const auto v = ed.finish();
        REQUIRE(v);
        window.setDocument(v, true);
        window.selection().select(doc::SelRef::entity("a"));
        window.details()->refreshNow();
    }
    QToolButton* pipette() const {
        for (QToolButton* b : window.details()->findChildren<QToolButton*>())
            if (b->objectName().endsWith(QStringLiteral(":pipette"))) return b;
        return nullptr;
    }
    std::vector<std::string> targets() const {
        const int i = window.document()->findEntity("a");
        const auto& refs = window.document()->entities[static_cast<size_t>(i)]->typed.refs;
        const auto it = refs.find("target");
        return it == refs.end() ? std::vector<std::string>{} : it->second.paths;
    }
};

render::PickHit hitOn(const char* id) {
    render::PickHit hit;
    hit.entityId = id;
    hit.pointEntity = true;
    return hit;
}

}   // namespace

TEST_CASE("pipette: the button asks for a click and the clicked entity becomes the target") {
    WithButton f;
    REQUIRE(f.pipette());
    CHECK_FALSE(f.window.pipetteActive());
    f.pipette()->click();
    CHECK(f.window.pipetteActive());
    CHECK_FALSE(f.window.pipetteClick(nullptr));   // nothing under the pointer: it keeps waiting
    CHECK(f.window.pipetteActive());
    const render::PickHit world = hitOn("w");
    CHECK_FALSE(f.window.pipetteClick(&world));    // the world is not a target
    CHECK(f.window.pipetteActive());
    const render::PickHit b = hitOn("b");
    CHECK(f.window.pipetteClick(&b));
    CHECK_FALSE(f.window.pipetteActive());
    CHECK(f.targets() == std::vector<std::string>{"b"});
    CHECK(f.window.selection().items().size() == 1);
}

TEST_CASE("pipette: it gives up on Esc and when the selection changes, and refuses the entity itself") {
    WithButton f;
    REQUIRE(f.pipette());
    f.pipette()->click();
    f.window.cancelPipette();
    CHECK_FALSE(f.window.pipetteActive());
    f.window.details()->refreshNow();
    f.pipette()->click();
    const render::PickHit self = hitOn("a");
    f.window.pipetteClick(&self);
    CHECK(f.targets().empty());
    f.pipette()->click();
    f.window.selection().select(doc::SelRef::entity("b"));
    CHECK_FALSE(f.window.pipetteActive());
}
