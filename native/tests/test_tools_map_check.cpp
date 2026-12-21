// DX.10: the map problems checker, one rule at a time on a small document.
#include <doctest.h>

#include <filesystem>
#include <fstream>

#include "doc/edit.h"
#include "doc/io.h"
#include "tools/map_check.h"

using namespace native;

namespace {

std::shared_ptr<const doc::DocumentVersion> docOf(const std::vector<core::Entity>& entities) {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    for (const core::Entity& e : entities) REQUIRE(ed.addEntity(e));
    const auto v = ed.finish();
    REQUIRE(v);
    return v;
}

core::Entity entity(const std::string& id, const std::string& classname, core::Vec3 origin = {1, 1, 1}) {
    core::Entity e;
    e.id = id;
    e.classname = classname;
    e.origin = origin;
    return e;
}

core::Entity world(const std::string& texture = "dev/grey") {
    core::Entity w = entity("w", "worldspawn", {0, 0, 0});
    w.brushes.push_back(core::Brush::makeBox("a", {0, 0, 0}, {10, 3, 10}, texture));
    return w;
}

std::vector<std::string> rules(const std::vector<tools::MapProblem>& p) {
    std::vector<std::string> out;
    for (const tools::MapProblem& x : p) out.push_back(x.rule);
    return out;
}

const core::EntityDefinitions& definitions() {
    static const core::EntityDefinitions d = core::parseEntityDefinitions(R"(
<point name="light" box="-8 -8 -8 8 8 8"><real key="radius" name="Radius" min="0" max="100">r</real><model key="model" name="Model">m</model></point>
<group name="func_door"><string key="speed" name="Speed">s</string></group>)");
    return d;
}

} // namespace

TEST_CASE("map check: a good map has no problems") {
    core::Entity l = entity("l", "light");
    l.keyvalues["radius"] = "5";
    tools::MapCheckContext c;
    c.definitions = &definitions();
    CHECK(tools::checkMap(*docOf({world(), l}), c).empty());
    CHECK(tools::problemSummary({}) == "");
}

TEST_CASE("map check: references to nothing, unknown keys and classes, ranges, empty brush entities and strays") {
    core::Entity l = entity("l", "light", {100, 1, 1});
    l.keyvalues["radius"] = "500";
    l.keyvalues["raduis"] = "3";
    l.keyvalues["target"] = "nobody";
    core::Entity odd = entity("o", "ligth");
    core::Entity door = entity("d", "func_door");
    door.refs["target"] = core::RefTargets("gone");
    tools::MapCheckContext c;
    c.definitions = &definitions();
    const auto p = tools::checkMap(*docOf({world(), l, odd, door}), c);
    const auto has = [&](const std::string& rule, const std::string& part) {
        for (const tools::MapProblem& x : p)
            if (x.rule == rule && x.message.find(part) != std::string::npos) return true;
        return false;
    };
    CHECK(has("reference", "\"nobody\""));
    CHECK(has("reference", "points at nothing"));
    CHECK(has("key", "\"raduis\""));
    CHECK(has("range", "radius = 500"));
    CHECK(has("class", "ligth"));
    CHECK(has("empty", "func_door"));
    CHECK(has("far", "light"));
    REQUIRE_FALSE(p.empty());
    CHECK(p.front().error);   // errors first
    CHECK_FALSE(p.back().error);
    CHECK(tools::problemSummary(p).find("errors") != std::string::npos);
    CHECK(tools::problemSummary(p).find("warnings") != std::string::npos);
}

TEST_CASE("map check: missing textures, files and graphs of the game folder") {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "native_map_check";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "textures" / "dev");
    std::ofstream(root / "textures" / "dev" / "grey.png") << "x";
    core::Entity l = entity("l", "light");
    l.keyvalues["model"] = "models/none.obj";
    l.keyvalues["graph"] = "scripts/none.rgraph.json";
    tools::MapCheckContext c;
    c.definitions = &definitions();
    c.assetsRoot = root;
    c.graph = [](const std::string&) { return tools::MapCheckContext::GraphState{true, "is missing"}; };
    const auto good = tools::checkMap(*docOf({world()}), c);
    CHECK(rules(good) == std::vector<std::string>{});
    const auto p = tools::checkMap(*docOf({world("dev/none"), l}), c);
    CHECK(rules(p) == std::vector<std::string>{"texture", "graph", "asset"});
    REQUIRE(p[0].select.size() == 1);
    CHECK(p[0].select[0].brushId == "a");
    std::filesystem::remove_all(root);
}
