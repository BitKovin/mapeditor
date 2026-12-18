// DX.16d: maps whose doors used `angles` as the turn get a one-time "Convert door angles to rotationOffset" action (tools/door_angles, the app action and the
// offer when such a map opens). Headless.
#include <doctest.h>

#include <QTemporaryDir>

#include <fstream>
#include <string>
#include <vector>

#include "app/actions/registry.h"
#include "core/entdef.h"
#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "tools/door_angles.h"
#include "ui/main_window.h"

using namespace native;
using namespace native::tools;

namespace {

// A brush class whose keys include a rotationOffset, and one without.
const core::EntityDefinitions& doorDefs() {
    static const core::EntityDefinitions d = core::parseEntityDefinitions(R"(
<group name="door_test" color="0.8 0.4 0.1">
<rotationOffset key="rotationOffset" name="Turn by">t</rotationOffset>
</group>
<group name="plain_test" color="0.5 0.5 0.5">
<string key="target" name="Target">t</string>
</group>)");
    return d;
}

core::Entity ent(const std::string& id, const std::string& classname, const core::Vec3& angles, const std::string& rotationOffset = {}) {
    core::Entity e;
    e.id = id;
    e.classname = classname;
    e.angles = angles;
    if (!rotationOffset.empty()) e.keyvalues["rotationOffset"] = rotationOffset;
    return e;
}

std::shared_ptr<const doc::DocumentVersion> docWith(const std::vector<core::Entity>& entities) {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    for (const core::Entity& e : entities) REQUIRE(ed.addEntity(e));
    const auto v = ed.finish();
    REQUIRE(v);
    return v;
}

const core::Entity& entityOf(const std::shared_ptr<const doc::DocumentVersion>& d, const std::string& id) {
    const int i = d->findEntity(id);
    REQUIRE(i >= 0);
    return d->entities[static_cast<size_t>(i)]->typed;
}

// The keyvalue's text ("" when unset).
std::string kv(const core::Entity& e, const std::string& key) {
    const auto it = e.keyvalues.find(key);
    return it == e.keyvalues.end() ? std::string() : it->second;
}

ui::Services services() {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    return sv;
}

const char* kEnt = R"(<classes>
<group name="door_test" color="0.8 0.4 0.1">
<rotationOffset key="rotationOffset" name="Turn by">t</rotationOffset>
</group>
<group name="plain_test" color="0.5 0.5 0.5">
<string key="target" name="Target">t</string>
</group>
</classes>
)";

// A window with those definitions and one door whose angles were the turn (0 90 0, no rotationOffset) plus one plain entity with angles.
struct WithAngleDoors {
    QTemporaryDir dir;
    ui::MainWindow window;
    explicit WithAngleDoors() : window(services()) {
        REQUIRE(dir.isValid());
        const std::string root = dir.path().toStdString();
        {
            std::ofstream out(root + "/entities.ent", std::ios::binary);
            REQUIRE(out.good());
            out << kEnt;
        }
        window.setAssetsRoot(root);
        window.loadEntityDefinitions();
        REQUIRE(window.entityDefinitions());
        const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
        REQUIRE(r.version);
        doc::VersionEditor ed(r.version);
        REQUIRE(ed.addEntity(ent("d", "door_test", {0, 90, 0})));
        REQUIRE(ed.addEntity(ent("p", "plain_test", {0, 90, 0})));
        const auto v = ed.finish();
        REQUIRE(v);
        window.setDocument(v, true);
    }
    bool actionEnabled() {
        const actions::ActionDef* def = window.registry().find("entity.convert_door_angles");
        if (!def) return false;
        ui::UiEnv uenv = window.uiEnv();
        actions::ActionEnv env{&uenv};
        return window.registry().isEnabled(*def, env, nullptr);
    }
};

} // namespace

TEST_CASE("door angles: the doors whose angles were the turn are the ones listed, in document order") {
    const auto d = docWith({ent("d1", "door_test", {0, 90, 0}),
                            ent("d2", "door_test", {0, 90, 0}, "0 45 0"),
                            ent("d3", "door_test", {0, 0, 0}),
                            ent("p1", "plain_test", {0, 90, 0}),
                            ent("d4", "door_test", {10, 0, 0}, "0 0 0")});
    const std::vector<std::string> ids = doorsWithAngleTurns(*d, &doorDefs());
    REQUIRE(ids.size() == 2);
    CHECK(ids[0] == "d1");   // angles, no rotationOffset
    CHECK(ids[1] == "d4");   // angles, rotationOffset "0 0 0" counts as unset
    CHECK(doorsWithAngleTurns(*d, nullptr).empty());
}

TEST_CASE("door angles: convertDoorAngles moves the angles into rotationOffset in one edit, and a second call has nothing to do") {
    const auto d = docWith({ent("d1", "door_test", {0, 90, 0}),
                            ent("d2", "door_test", {0, 90, 0}, "0 45 0"),
                            ent("d3", "door_test", {0, 0, 0}),
                            ent("p1", "plain_test", {0, 90, 0})});
    const EditResult r = convertDoorAngles(d, &doorDefs());
    REQUIRE(r.ok());
    CHECK(r.label == "Convert door angles");
    CHECK(kv(entityOf(r.version, "d1"), "rotationOffset") == "0 90 0");
    CHECK(entityOf(r.version, "d1").angles.y == 0);
    CHECK(entityOf(r.version, "d1").angles.x == 0);
    CHECK(entityOf(r.version, "d1").angles.z == 0);
    // the others are untouched
    CHECK(kv(entityOf(r.version, "d2"), "rotationOffset") == "0 45 0");
    CHECK(entityOf(r.version, "d2").angles.y == 90);
    CHECK(entityOf(r.version, "d3").keyvalues.count("rotationOffset") == 0);
    CHECK(entityOf(r.version, "p1").keyvalues.count("rotationOffset") == 0);
    CHECK(entityOf(r.version, "p1").angles.y == 90);
    CHECK_FALSE(convertDoorAngles(r.version, &doorDefs()).ok());
}

TEST_CASE("door angles: the action converts, one undo restores the angles and removes the key, and it is disabled when nothing is left") {
    WithAngleDoors f;
    CHECK(f.actionEnabled());
    REQUIRE(f.window.runAction("entity.convert_door_angles"));
    {
        const auto& e = entityOf(f.window.document(), "d");
        CHECK(kv(e, "rotationOffset") == "0 90 0");
        CHECK(e.angles.y == 0);
    }
    CHECK(entityOf(f.window.document(), "p").angles.y == 90);   // the plain class is not a door
    CHECK_FALSE(f.actionEnabled());                              // nothing left to convert
    f.window.undo();
    {
        const auto& e = entityOf(f.window.document(), "d");
        CHECK(e.angles.y == 90);
        CHECK(e.keyvalues.count("rotationOffset") == 0);
    }
    CHECK(f.actionEnabled());                                    // the undo brought the turn back into the angles
}
