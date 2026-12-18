// DX.18a: prefab instances update while they are dragged (offscreen native_tests, never shown): the pure change helpers, one expansion
// at a time with intermediate results applied during a drag, the synchronous path without a job pool, and removal while expanded.
#include <doctest.h>

#include <QApplication>
#include <QElapsedTimer>
#include <QObject>
#include <QTemporaryDir>

#include <cmath>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

#include "base/jobs.h"
#include "core/document.h"
#include "doc/document.h"
#include "doc/edit.h"
#include "doc/io.h"
#include "doc/prefabs.h"
#include "ui/main_window.h"

namespace fs = std::filesystem;
using namespace native;

namespace {

// A scratch assets folder with copies of the shipped prefabs (so the tests never touch the repository).
struct Assets {
    QTemporaryDir dir;
    fs::path root;
    Assets() {
        root = fs::path(dir.path().toStdString());
        fs::create_directories(root / "prefabs");
        for (const char* name : {"door_frame.map.json", "hinge.map.json"})
            fs::copy_file(fs::path(NATIVE_CORE_ASSETS_DIR) / "prefabs" / name, root / "prefabs" / name);
    }
};

ui::Services docServices(const Assets& a, base::JobPool* jobs) {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    sv.assetsRoot = a.root.generic_string();
    sv.jobs = jobs;
    return sv;
}

bool waitUntil(const std::function<bool()>& cond, int timeoutMs = 10000) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        if (cond()) return true;
        QApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return cond();
}

std::shared_ptr<const doc::DocumentVersion> emptyDoc() {
    const doc::LoadResult r = doc::loadDocumentText(std::string("{\"entities\": [], \"schemaVersion\": \"") + core::kSchemaVersion + "\"}");
    REQUIRE(r.version);
    return r.version;
}

// The origin x of the entity with the shortest instance path of the instance `id` (its own entity), nullopt when the expansion does
// not have the instance.
std::optional<double> rootOriginX(const std::shared_ptr<const doc::Expansion>& e, const std::string& id) {
    if (!e) return std::nullopt;
    std::optional<size_t> best;
    std::optional<double> x;
    for (const auto& i : e->instances) {
        if (i->instanceId != id) continue;
        for (const auto& r : *i->entities) {
            if (!best || r.instancePath.size() < *best) {
                best = r.instancePath.size();
                x = r.entity.origin.x;
            }
        }
    }
    return x;
}

std::shared_ptr<const doc::InstanceExpansion> fakeInstance(const std::string& id) {
    auto i = std::make_shared<doc::InstanceExpansion>();
    i->instanceId = id;
    i->entities = std::make_shared<const std::vector<core::ResolvedEntity>>();
    return i;
}

} // namespace

TEST_CASE("prefab drag: instanceIds and changedInstances are pure helpers") {
    doc::Expansion a;
    a.instances = {fakeInstance("b"), fakeInstance("a"), fakeInstance("c")};
    CHECK(doc::instanceIds(a) == std::vector<std::string>{"b", "a", "c"});   // document order

    CHECK(doc::changedInstances(nullptr, a) == std::vector<std::string>{"b", "a", "c"});   // no before: every id

    doc::Expansion b;
    b.instances = {a.instances[0], fakeInstance("a"), a.instances[2]};   // "a" replaced, the others reuse the pointer
    CHECK(doc::changedInstances(&a, b) == std::vector<std::string>{"a"});

    doc::Expansion c;
    c.instances = {a.instances[0], a.instances[2]};   // "a" removed
    CHECK(doc::changedInstances(&a, c) == std::vector<std::string>{"a"});

    doc::Expansion d;
    d.instances = {fakeInstance("z"), a.instances[2]};   // "z" added, "b" and "a" removed
    CHECK(doc::changedInstances(&a, d) == std::vector<std::string>{"z", "b", "a"});
}

TEST_CASE("prefab drag: one expansion at a time, intermediate results applied while the document moves on") {
    Assets assets;
    base::JobPool jobs(2);
    ui::MainWindow window(docServices(assets, &jobs));
    window.setDocument(emptyDoc(), true);

    core::PrefabInstance p;
    p.id = "pi_drag";
    p.file = "prefabs/door_frame.map.json";
    doc::VersionEditor ed(window.document());
    REQUIRE(ed.addInstance(p));
    REQUIRE(window.commitEdit("Add", ed.finish()));
    REQUIRE(waitUntil([&] { return window.prefabExpansion() && !window.prefabExpansion()->instances.empty(); }, 10000));
    CHECK(window.prefabExpansion()->problems().empty());
    const std::optional<double> baseX = rootOriginX(window.prefabExpansion(), "pi_drag");
    REQUIRE(baseX);

    std::vector<uint64_t> seen;
    QObject::connect(&window, &ui::MainWindow::prefabExpansionChanged, [&] {
        if (window.prefabExpansion()) seen.push_back(window.prefabExpansion()->documentVersion);
    });

    // a drag: ten versions in a row, each moving the instance by 16 units on x, without processing events between them
    const uint64_t started0 = window.prefabExpansionsStarted();
    for (int i = 1; i <= 10; ++i) {
        doc::VersionEditor moved(window.document());
        core::PrefabInstance p2 = window.document()->instances[0]->typed;
        p2.origin = {16.0 * i, 0, 0};
        REQUIRE(moved.replaceInstance(p2));
        REQUIRE(window.commitEdit("Move", moved.finish()));
    }
    CHECK(window.prefabExpansionsStarted() <= started0 + 1);   // no second job while the first one runs

    // the expansion catches up with the newest version
    const double finalX = *baseX + 160.0;
    REQUIRE(waitUntil(
        [&] {
            const auto x = rootOriginX(window.prefabExpansion(), "pi_drag");
            return x && std::abs(*x - finalX) < 1e-6;
        },
        10000));
    CHECK(window.prefabExpansionsStarted() <= started0 + 2);   // at most one follow-up expansion for the newest version

    // an intermediate result was applied, not discarded: a recorded version is older than the final one
    CHECK_FALSE(seen.empty());
    const uint64_t finalVersion = window.prefabExpansion()->documentVersion;
    bool sawOlder = false;
    for (const uint64_t v : seen)
        if (v < finalVersion) sawOlder = true;
    CHECK(sawOlder);
}

TEST_CASE("prefab drag: without a job pool adding and moving an instance updates the expansion at once") {
    Assets assets;
    ui::MainWindow window(docServices(assets, nullptr));
    window.setDocument(emptyDoc(), true);

    core::PrefabInstance p;
    p.id = "pi_sync";
    p.file = "prefabs/door_frame.map.json";
    doc::VersionEditor ed(window.document());
    REQUIRE(ed.addInstance(p));
    REQUIRE(window.commitEdit("Add", ed.finish()));
    REQUIRE(window.prefabExpansion());
    REQUIRE_FALSE(window.prefabExpansion()->instances.empty());
    const std::optional<double> baseX = rootOriginX(window.prefabExpansion(), "pi_sync");
    REQUIRE(baseX);

    doc::VersionEditor moved(window.document());
    core::PrefabInstance p2 = window.document()->instances[0]->typed;
    p2.origin = {32.0, 0, 0};
    REQUIRE(moved.replaceInstance(p2));
    REQUIRE(window.commitEdit("Move", moved.finish()));

    CHECK(window.prefabExpansion()->documentVersion == window.document()->version);
    const std::optional<double> x = rootOriginX(window.prefabExpansion(), "pi_sync");
    REQUIRE(x);
    CHECK(std::abs(*x - (*baseX + 32.0)) < 1e-6);
}

TEST_CASE("prefab drag: removing the instance while it is expanded clears it from the expansion") {
    Assets assets;
    base::JobPool jobs(2);
    ui::MainWindow window(docServices(assets, &jobs));
    window.setDocument(emptyDoc(), true);

    core::PrefabInstance p;
    p.id = "pi_gone";
    p.file = "prefabs/door_frame.map.json";
    doc::VersionEditor ed(window.document());
    REQUIRE(ed.addInstance(p));
    REQUIRE(window.commitEdit("Add", ed.finish()));
    REQUIRE(waitUntil([&] { return window.prefabExpansion() && !window.prefabExpansion()->instances.empty(); }, 10000));

    doc::VersionEditor removed(window.document());
    REQUIRE(removed.removeInstance("pi_gone"));
    REQUIRE(window.commitEdit("Remove", removed.finish()));
    REQUIRE(waitUntil([&] { return window.prefabExpansion() && window.prefabExpansion()->instances.empty(); }, 10000));
}
