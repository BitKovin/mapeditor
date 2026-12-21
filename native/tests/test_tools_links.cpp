// tools/entity_links: what targets what, and copying key values.
#include <doctest.h>

#include "doc/edit.h"
#include "doc/io.h"
#include "tools/entity_links.h"

using namespace native;
using doc::SelRef;

namespace {

core::Entity ent(const std::string& id, const std::string& cls) {
    core::Entity e;
    e.id = id;
    e.classname = cls;
    return e;
}

} // namespace

TEST_CASE("entity links: both directions, prefab paths listed but not followed") {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::Entity button = ent("button", "func_button");
    button.refs["target"].paths = {"door", "inst/lamp"};
    core::Entity door = ent("door", "func_door");
    door.keyvalues["targetname"] = "gate";
    door.keyvalues["speed"] = "4";
    core::Entity other = ent("other", "func_door");
    REQUIRE(ed.addEntity(button));
    REQUIRE(ed.addEntity(door));
    REQUIRE(ed.addEntity(other));
    const auto v = ed.finish();
    REQUIRE(v);

    const tools::EntityLinks of = tools::entityLinks(*v, "button");
    REQUIRE(of.out.size() == 2);
    CHECK(of.out[0].entityId == "door");
    CHECK(of.out[0].label == "\"gate\"  door");
    CHECK(of.out[0].here);
    CHECK_FALSE(of.out[1].here);
    CHECK(of.in.empty());
    const tools::EntityLinks back = tools::entityLinks(*v, "door");
    REQUIRE(back.in.size() == 1);
    CHECK(back.in[0].key == "target");
    CHECK(back.in[0].entityId == "button");

    const auto keys = tools::copiedKeys(v->entities[1]->typed);
    CHECK(keys == std::map<std::string, std::string>{{"speed", "4"}});
    const tools::EditResult pasted = tools::pasteKeys(v, {SelRef::entity("other")}, keys);
    REQUIRE(pasted.ok());
    CHECK(pasted.version->entities[2]->typed.keyvalues.at("speed") == "4");
    CHECK_FALSE(tools::pasteKeys(pasted.version, {SelRef::entity("other")}, keys).ok());   // nothing to change
    CHECK_FALSE(tools::pasteKeys(v, {}, keys).ok());
}
