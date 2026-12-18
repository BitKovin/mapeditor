// DX.16c: prefab flatten / export transforms the positionOffset / rotationOffset keys with the instance (the Core resolver applies the
// same rule as tools/offsets: T' = m.T, the rotation offset conjugated by the instance's linear part). Headless.
#include <doctest.h>

#include <cmath>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/entdef.h"
#include "core/prefab.h"
#include "doc/edit.h"
#include "doc/io.h"
#include "doc/prefabs.h"
#include "scene/point_box.h"
#include "tools/offsets.h"

using namespace core;
using namespace native;
using V3 = scene::V3;

namespace {

// A door class with the two offset keys, as the .ent file writes them.
const char* kMoverDef = R"(
<point name="mover_test" color="0.8 0.4 0.1">
<positionOffset key="targetLocation" name="Move by">m</positionOffset>
<rotationOffset key="rotationOffset" name="Turn by">t</rotationOffset>
</point>)";

const core::EntityDefinitions& moverDefs() {
    static const core::EntityDefinitions d = core::parseEntityDefinitions(kMoverDef);
    return d;
}

// Small helper: an in-memory "filesystem" of documents (as core/tests/test_prefab.cpp), so these tests don't touch disk.
struct FakeFs {
    std::unordered_map<std::string, Document> docs;

    DocumentLoader loader() {
        return [this](const std::string& path) -> const Document& {
            auto it = docs.find(path);
            if (it == docs.end()) throw std::runtime_error("FakeFs: no such document: " + path);
            return it->second;
        };
    }
};

// A prefab with one mover_test door: origin (1, 0, 0), targetLocation "0 2 0", rotationOffset "0 90 0".
FakeFs prefabFs() {
    FakeFs fs;
    Document child;
    Entity e;
    e.id = "door_01";
    e.classname = "mover_test";
    e.origin = Vec3{1, 0, 0};
    e.keyvalues["targetLocation"] = "0 2 0";
    e.keyvalues["rotationOffset"] = "0 90 0";
    child.entities.push_back(e);
    fs.docs["mover.map.json"] = child;
    return fs;
}

PrefabInstance instanceOf(const std::string& id) {
    PrefabInstance p;
    p.id = id;
    p.file = "mover.map.json";
    return p;
}

Document rootWith(const PrefabInstance& inst) {
    Document root;
    root.prefabInstances.push_back(inst);
    return root;
}

V3 nv(const Vec3& v) { return {v.x, v.y, v.z}; }

void near(const V3& a, const V3& b, double eps = 1e-6) {
    for (int i = 0; i < 3; ++i) CHECK(std::fabs(a[static_cast<size_t>(i)] - b[static_cast<size_t>(i)]) < eps);
}

// A keyvalue that must be three numbers.
V3 parse3(const std::string& s) {
    std::istringstream is(s);
    double x = 0, y = 0, z = 0;
    REQUIRE(static_cast<bool>(is >> x >> y >> z));
    return {x, y, z};
}

const Entity& only(const std::vector<ResolvedEntity>& r) {
    REQUIRE(r.size() == 1);
    return r[0].entity;
}

// The instance's affine point map: scale first, then the instance rotation, then the origin (the root's Xf composed with the instance).
V3 mapPoint(const PrefabInstance& inst, const V3& p) {
    const Vec3 s = inst.scale.value_or(Vec3{1, 1, 1});
    const V3 sp{p[0] * s.x, p[1] * s.y, p[2] * s.z};
    const V3 r = scene::apply3(scene::rotationFromAngles(nv(inst.angles)), sp);
    return {r[0] + inst.origin.x, r[1] + inst.origin.y, r[2] + inst.origin.z};
}

// The prefab's own door: pivot (1, 0, 0), T (0, 2, 0), Roff (0, 90, 0); the point near it is kV.
const V3 kPivot{1, 0, 0}, kT{0, 2, 0}, kRoff{0, 90, 0}, kV{2, 1, 0};

// The end pose (t = 1) of the prefab's door, and of the same door after the instance's map: the point kV ends at the mapped end pose.
void checkEndPose(const PrefabInstance& inst, const Entity& e) {
    const V3 expect = mapPoint(inst, tools::posePoint(kV, kPivot, kT, kRoff, 1.0));
    const V3 got = tools::posePoint(mapPoint(inst, kV), mapPoint(inst, kPivot), parse3(e.keyvalues.at("targetLocation")),
                                    parse3(e.keyvalues.at("rotationOffset")), 1.0);
    near(got, expect);
}

}  // namespace

TEST_CASE("prefab offsets: a turned instance transforms the offset keys and keeps the end pose") {
    FakeFs fs = prefabFs();
    PrefabInstance inst = instanceOf("pi_1");
    inst.angles = Vec3{0, 90, 0};
    const Document root = rootWith(inst);

    ResolveOptions opts;
    opts.definitions = &moverDefs();
    const std::vector<ResolvedEntity> res = resolvePrefabs(root, fs.loader(), opts);
    const Entity& e = only(res);

    // targetLocation = rot * T
    near(parse3(e.keyvalues.at("targetLocation")), scene::apply3(scene::rotationFromAngles({0, 90, 0}), kT));
    // rotationOffset: the same rule as the editor's (tools/offsets)
    const scene::Mat3 m = scene::rotationFromAngles({0, 90, 0});
    near(parse3(e.keyvalues.at("rotationOffset")), tools::mapRotationOffset(kRoff, m));
    checkEndPose(inst, e);
}

TEST_CASE("prefab offsets: a mirrored instance flips the rotation offset and keeps the end pose") {
    FakeFs fs = prefabFs();
    PrefabInstance inst = instanceOf("pi_1");
    inst.scale = Vec3{-1, 1, 1};
    const Document root = rootWith(inst);

    ResolveOptions opts;
    opts.definitions = &moverDefs();
    const std::vector<ResolvedEntity> res = resolvePrefabs(root, fs.loader(), opts);
    const Entity& e = only(res);

    // T along the mirrored axis stays; the turn about y reverses: "0 90 0" -> "0 -90 0"
    near(parse3(e.keyvalues.at("targetLocation")), kT);
    near(parse3(e.keyvalues.at("rotationOffset")), V3{0, -90, 0});
    checkEndPose(inst, e);
}

TEST_CASE("prefab offsets: a uniform scale doubles the position offset and leaves the rotation offset text") {
    FakeFs fs = prefabFs();
    PrefabInstance inst = instanceOf("pi_1");
    inst.scale = Vec3{2, 2, 2};
    const Document root = rootWith(inst);

    ResolveOptions opts;
    opts.definitions = &moverDefs();
    const std::vector<ResolvedEntity> res = resolvePrefabs(root, fs.loader(), opts);
    const Entity& e = only(res);

    CHECK(e.keyvalues.at("targetLocation") == "0 4 0");
    CHECK(e.keyvalues.at("rotationOffset") == "0 90 0");   // a positive uniform scale keeps the turn: no rewrite
    checkEndPose(inst, e);
}

TEST_CASE("prefab offsets: an instance without a transform leaves both texts as they are") {
    FakeFs fs = prefabFs();
    const Document root = rootWith(instanceOf("pi_1"));

    ResolveOptions opts;
    opts.definitions = &moverDefs();
    const std::vector<ResolvedEntity> res = resolvePrefabs(root, fs.loader(), opts);
    const Entity& e = only(res);

    CHECK(e.keyvalues.at("targetLocation") == "0 2 0");
    CHECK(e.keyvalues.at("rotationOffset") == "0 90 0");
}

TEST_CASE("prefab offsets: without definitions the texts are copied as they are (the old behaviour)") {
    FakeFs fs = prefabFs();
    PrefabInstance inst = instanceOf("pi_1");
    inst.angles = Vec3{0, 90, 0};
    const Document root = rootWith(inst);

    const std::vector<ResolvedEntity> res = resolvePrefabs(root, fs.loader(), ResolveOptions{});
    const Entity& e = only(res);

    CHECK(e.keyvalues.at("targetLocation") == "0 2 0");
    CHECK(e.keyvalues.at("rotationOffset") == "0 90 0");
}

TEST_CASE("prefab offsets: an instance override of targetLocation is transformed too") {
    FakeFs fs = prefabFs();
    PrefabInstance inst = instanceOf("pi_1");
    inst.angles = Vec3{0, 90, 0};
    inst.overrides["door_01"].keyvalues["targetLocation"] = "0 0 3";
    const Document root = rootWith(inst);

    ResolveOptions opts;
    opts.definitions = &moverDefs();
    const std::vector<ResolvedEntity> res = resolvePrefabs(root, fs.loader(), opts);
    const Entity& e = only(res);

    // the override is in the instance's frame: rot * (0, 0, 3) = (3, 0, 0) for yaw 90
    near(parse3(e.keyvalues.at("targetLocation")), scene::apply3(scene::rotationFromAngles({0, 90, 0}), V3{0, 0, 3}));
    near(parse3(e.keyvalues.at("rotationOffset")), V3{0, 90, 0});   // the turn about y survives the yaw (the text may read "-0 90 0")
}

TEST_CASE("prefab offsets: flattenForCompile with the definitions gives the same values as resolvePrefabs") {
    FakeFs fs = prefabFs();
    PrefabInstance inst = instanceOf("pi_1");
    inst.angles = Vec3{0, 90, 0};
    inst.scale = Vec3{-1, 1, 1};
    const Document root = rootWith(inst);

    ResolveOptions ropts;
    ropts.definitions = &moverDefs();
    FlattenOptions fopts;
    fopts.definitions = &moverDefs();
    const std::vector<ResolvedEntity> res = resolvePrefabs(root, fs.loader(), ropts);
    const Entity& e = only(res);
    const FlattenResult flat = flattenForCompile(root, fs.loader(), fopts);
    REQUIRE(flat.entities.size() == 1);
    CHECK(flat.entities[0].entity.keyvalues.at("targetLocation") == e.keyvalues.at("targetLocation"));
    CHECK(flat.entities[0].entity.keyvalues.at("rotationOffset") == e.keyvalues.at("rotationOffset"));
}

TEST_CASE("prefab offsets: PrefabResolver with setDefinitions resolves the turned instance with transformed offsets") {
    doc::PrefabLibrary lib;
    Document child;
    Entity e;
    e.id = "door_01";
    e.classname = "mover_test";
    e.origin = Vec3{1, 0, 0};
    e.keyvalues["targetLocation"] = "0 2 0";
    e.keyvalues["rotationOffset"] = "0 90 0";
    child.entities.push_back(e);
    lib.setMemory("mover.map.json", child);

    doc::PrefabResolver resolver{lib};
    resolver.setDefinitions(std::make_shared<core::EntityDefinitions>(core::parseEntityDefinitions(kMoverDef)));

    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    PrefabInstance inst = instanceOf("pi_1");
    inst.angles = Vec3{0, 90, 0};
    REQUIRE(ed.addInstance(inst));
    auto version = ed.finish();
    REQUIRE(version);

    const auto exp = resolver.expand(*version);
    REQUIRE(exp->instances.size() == 1);
    CHECK(exp->instances[0]->problems.empty());
    const std::vector<ResolvedEntity> flat = exp->flat();
    REQUIRE(flat.size() == 1);
    const Entity& re = flat[0].entity;
    near(parse3(re.keyvalues.at("targetLocation")), scene::apply3(scene::rotationFromAngles({0, 90, 0}), kT));
    near(parse3(re.keyvalues.at("rotationOffset")), tools::mapRotationOffset(kRoff, scene::rotationFromAngles({0, 90, 0})));
    checkEndPose(inst, re);
}
