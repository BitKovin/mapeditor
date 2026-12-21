// DX.18b: an entity inside a prefab instance -- where it stands, moving / turning / editing it as overrides of the instance, its
// Outliner row and Details form.
#include <doctest.h>

#include <algorithm>
#include <cmath>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/prefabs.h"
#include "tools/details.h"
#include "tools/outliner.h"
#include "tools/prefab_inner.h"

using namespace native;
using core::Vec3;

namespace {

core::Entity pt(const std::string& id, Vec3 origin, const std::string& cls) {
    core::Entity e;
    e.id = id;
    e.classname = cls;
    e.origin = origin;
    return e;
}

struct Rig {
    doc::PrefabLibrary lib;
    doc::PrefabResolver resolver{lib};
    std::shared_ptr<const doc::DocumentVersion> version;

    Rig() {
        core::Document leaf;
        leaf.entities.push_back(pt("q", {0, 2, 0}, "info_null"));
        lib.setMemory("leaf.map.json", leaf);
        core::Document a;
        core::Entity lamp = pt("p", {1, 0, 0}, "light_point");
        lamp.keyvalues["targetname"] = "lamp";
        lamp.keyvalues["brightness"] = "2";
        a.entities.push_back(lamp);
        core::PrefabInstance n;
        n.id = "n";
        n.file = "leaf.map.json";
        n.origin = {3, 0, 0};
        a.prefabInstances.push_back(n);
        lib.setMemory("a.map.json", a);

        const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
        REQUIRE(r.version);
        doc::VersionEditor ed(r.version);
        core::PrefabInstance i;
        i.id = "i";
        i.file = "a.map.json";
        i.origin = {10, 0, 0};
        i.angles = {0, 90, 0};
        i.scale = Vec3{2, 2, 2};
        REQUIRE(ed.addInstance(i));
        version = ed.finish();
    }

    const core::Entity resolved(const std::string& source) {
        for (const core::ResolvedEntity& r : resolver.expand(*version)->flat())
            if (r.sourceEntityId == source) return r.entity;
        return {};
    }
    tools::InnerEntity inner(const std::string& path) {
        const auto in = tools::innerEntity(*version, lib, tools::innerRef("i", path));
        REQUIRE(in);
        return *in;
    }
    const core::PrefabInstance& instance() const { return version->instances.front()->typed; }
    void take(const tools::EditResult& r) {
        REQUIRE(r.version);
        version = r.version;
    }
};

bool near(const Vec3& a, const Vec3& b) { return std::abs(a.x - b.x) < 1e-6 && std::abs(a.y - b.y) < 1e-6 && std::abs(a.z - b.z) < 1e-6; }
Vec3 vec(const scene::V3& v) { return {v[0], v[1], v[2]}; }

} // namespace

TEST_CASE("prefab inner: references and override paths") {
    const doc::SelRef direct = tools::innerRef("i", "p");
    CHECK(tools::isInner(direct));
    CHECK(tools::innerPath(direct) == "p");
    const doc::SelRef nested = tools::innerRef("i", "n/q");
    CHECK(nested.instancePath == std::vector<std::string>{"i", "n"});
    CHECK(nested.entityId == "q");
    CHECK(tools::innerPath(nested) == "n/q");
    CHECK_FALSE(tools::isInner(doc::SelRef::instance("i")));
}

TEST_CASE("prefab inner: it stands where the expansion puts it, and moving or turning it writes an override") {
    Rig rig;
    for (const std::string path : {"p", "n/q"}) {
        const std::string source = path == "p" ? "p" : "q";
        CHECK(near(vec(rig.inner(path).worldOrigin()), rig.resolved(source).origin));
    }
    const Vec3 start = rig.resolved("q").origin;
    rig.take(tools::moveInner(rig.version, rig.inner("n/q"), {start.x + 1, start.y, start.z - 2}));
    CHECK(near(rig.resolved("q").origin, {start.x + 1, start.y, start.z - 2}));
    CHECK(rig.instance().overrides.at("n/q").origin);
    rig.take(tools::moveInner(rig.version, rig.inner("n/q"), {start.x, start.y, start.z}));
    CHECK_FALSE((rig.instance().overrides.count("n/q") && rig.instance().overrides.at("n/q").origin));   // back where the prefab has it

    const scene::Mat3 quarter = scene::rotationFromAngles({0, 90, 0});
    rig.take(tools::rotateInner(rig.version, rig.inner("p"), quarter));
    CHECK(std::abs(std::abs(rig.resolved("p").angles.y) - 180) < 1e-6);
}

TEST_CASE("prefab inner: Details edits are overrides, a value equal to the prefab's is none, delete removes it from this instance") {
    Rig rig;
    const doc::SelRef sel = tools::innerRef("i", "p");
    const auto form = [&] {
        const auto flat = rig.resolver.expand(*rig.version)->flat();
        tools::DetailsContext ctx;
        ctx.doc = rig.version;
        ctx.selection = &sel;
        ctx.library = &rig.lib;
        ctx.prefab = &flat;
        return tools::buildDetails(ctx);
    };
    const auto row = [](const tools::DetailsForm& f, const std::string& label) {
        for (const tools::DetailsRow& r : f.rows)
            if (r.label == label) return r;
        FAIL("no row " << label);
        return tools::DetailsRow{};
    };
    tools::DetailsForm f = form();
    CHECK(f.mode == tools::DetailsForm::Mode::Inside);
    CHECK(f.title == "light_point");
    CHECK_FALSE(row(f, "targetname").changed);

    tools::EditValue v;
    v.text = "hall lamp";
    rig.take(tools::applyDetailsEdit(rig.version, nullptr, row(f, "targetname").edit, v));
    CHECK(rig.instance().overrides.at("p").keyvalues.at("targetname") == "hall lamp");
    CHECK(rig.resolved("p").keyvalues.at("targetname") == "hall lamp");
    f = form();
    CHECK(row(f, "targetname").changed);
    v.text = "lamp";   // what the prefab says
    rig.take(tools::applyDetailsEdit(rig.version, nullptr, row(f, "targetname").edit, v));
    CHECK_FALSE((rig.instance().overrides.count("p") && rig.instance().overrides.at("p").keyvalues.count("targetname")));

    f = form();
    tools::DetailsEdit origin = row(f, "origin").edit;
    origin.axis = 1;
    tools::EditValue n;
    n.number = 5;
    rig.take(tools::applyDetailsEdit(rig.version, nullptr, origin, n));
    CHECK(near(*rig.instance().overrides.at("p").origin, {1, 5, 0}));
    rig.take(tools::applyDetailsEdit(rig.version, nullptr, row(form(), "origin").reset, {}));

    rig.take(tools::applyDetailsEdit(rig.version, nullptr, row(form(), "Delete in instance").reset, {}));
    CHECK(rig.resolved("p").id.empty());
}

TEST_CASE("prefab inner: the Outliner opens an instance into its entities") {
    Rig rig;
    const auto flat = rig.resolver.expand(*rig.version)->flat();
    tools::OutlinerState state;
    tools::OutlinerModel m = tools::buildOutliner(*rig.version, {}, {}, state, &flat);
    REQUIRE(m.rows.size() == 1);
    CHECK(m.rows[0].foldable);
    CHECK_FALSE(m.rows[0].open);
    state.expanded.insert("i");
    const doc::SelRef sel = tools::innerRef("i", "n/q");
    m = tools::buildOutliner(*rig.version, {sel}, {}, state, &flat);
    REQUIRE(m.rows.size() == 3);
    CHECK(m.rows[1].kind == tools::OutlinerRow::Kind::Inner);
    CHECK(m.rows[1].key == "x:i/p");
    CHECK(m.rows[1].target == "lamp");
    CHECK(m.rows[2].key == "x:i/n/q");
    CHECK(m.rows[2].selected);
    CHECK(tools::revealKeys(sel).front() == "x:i/n/q");
    state.expanded.clear();
    state.query = "lamp";   // searching opens what matches
    m = tools::buildOutliner(*rig.version, {}, {}, state, &flat);
    REQUIRE(m.rows.size() == 2);
    CHECK(m.rows[1].key == "x:i/p");
}
