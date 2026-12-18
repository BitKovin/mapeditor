// DX.8d: the "Graph variables" section of the Details entity form: one typed row per exposed variable of the entity's graph
// (checkbox, integer, number, text), the graph's default when the entity does not override it, a reset button that removes the
// override, and the var_* keys the graph no longer has as stale rows with a remove button; the panel's provider reads the graph
// file from the game folder. Offscreen (native_tests, no visible windows).
#include <doctest.h>

#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>

#include <algorithm>
#include <filesystem>
#include <fstream>

#include <rgraph/rgraph.h>

#include "core/entdef.h"
#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "tools/details.h"
#include "tools/entity_edit.h"
#include "ui/details_panel.h"
#include "ui/main_window.h"

using namespace native;
using doc::SelRef;
using tools::DetailsEdit;
using tools::DetailsRow;
using tools::EditValue;
using tools::RowKind;

namespace {

using DocPtr = std::shared_ptr<const doc::DocumentVersion>;

DocPtr emptyDoc() {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    return r.version;
}

// The game's classes of these tests: one logic class with a graph key (DX.8a).
const core::EntityDefinitions& graphDefs() {
    static const core::EntityDefinitions d = core::parseEntityDefinitions(R"(<classes>
<point name="logic_graph" color="0.5 0.5 0.5" box="-8 -8 -8 8 8 8">
Logic.
    <graph key="graph" name="Graph" value="" />
</point>
</classes>)");
    return d;
}

// The fixed set of exposed variables the pure tests hand to the provider.
std::vector<tools::GraphVar> fixedVars() {
    return {
        {"speed", "float", "1.0"},
        {"open", "bool", "true"},
        {"count", "int32", ""},
        {"label", "string", "\"door\""},
        {"pos", "vec3", ""},
    };
}

// A document with one logic_graph entity: graph = scripts/a.rgraph.json, var_speed = "2.5", var_old = "1".
DocPtr varDoc(std::string& idOut) {
    DocPtr d = emptyDoc();
    const auto r = tools::addPointEntity(d, "logic_graph", {0, 0, 0},
                                         {{"graph", "scripts/a.rgraph.json"}, {"var_speed", "2.5"}, {"var_old", "1"}});
    INFO(r.error);
    REQUIRE(r.ok());
    REQUIRE(r.select.size() == 1);
    idOut = r.select[0].entityId;
    return r.version;
}

using VarProvider = std::function<std::optional<std::vector<tools::GraphVar>>(const std::string&)>;

tools::DetailsForm formFor(const DocPtr& d, const std::string& entityId, const VarProvider& provider) {
    const SelRef sel = SelRef::entity(entityId);
    tools::DetailsContext ctx;
    ctx.doc = d;
    ctx.selection = &sel;
    ctx.defs = &graphDefs();
    ctx.graphVars = provider;
    return tools::buildDetails(ctx);
}

const DetailsRow* rowOf(const tools::DetailsForm& f, const std::string& label) {
    for (const DetailsRow& r : f.rows)
        if (r.label == label && r.kind != RowKind::Section) return &r;
    return nullptr;
}

// The index of a Section row, -1 when there is none.
int sectionIndex(const tools::DetailsForm& f, const std::string& label) {
    for (size_t i = 0; i < f.rows.size(); ++i)
        if (f.rows[i].kind == RowKind::Section && f.rows[i].label == label) return static_cast<int>(i);
    return -1;
}

// The labels of the rows between a section and the next one (the AddKey row excluded).
std::vector<std::string> rowsAfter(const tools::DetailsForm& f, const std::string& section) {
    std::vector<std::string> out;
    const int i = sectionIndex(f, section);
    if (i < 0) return out;
    for (size_t j = static_cast<size_t>(i) + 1; j < f.rows.size() && f.rows[j].kind != RowKind::Section; ++j)
        if (f.rows[j].kind != RowKind::AddKey) out.push_back(f.rows[j].label);
    return out;
}

ui::Services services() {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    return sv;
}

// Writes `text` to `path` (the folders are created first).
void writeFile(const std::filesystem::path& path, const std::string& text) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    REQUIRE(out.good());
    out << text;
}

const char* kGraphEnt = R"(<classes>
<point name="logic_graph" color="0.5 0.5 0.5" box="-8 -8 -8 8 8 8">
Logic.
    <graph key="graph" name="Graph" value="" />
</point>
</classes>
)";

// A window with those definitions, the game folder holding scripts/a.rgraph.json (one exposed float variable `speed` with the
// default "1.5", one non-exposed `secret`) and one logic_graph entity selected whose `graph` is that file and var_speed = "2.5".
struct WithVars {
    QTemporaryDir dir;
    ui::MainWindow window;
    explicit WithVars() : window(services()) {
        REQUIRE(dir.isValid());
        const std::filesystem::path root = dir.path().toStdString();
        writeFile(root / "entities.ent", kGraphEnt);
        rgraph::Document doc;
        doc.name = "a";
        doc.variables.push_back({"speed", "float", "1.5", true});
        doc.variables.push_back({"secret", "int32", "", false});
        writeFile(root / "scripts/a.rgraph.json", doc.Save());
        window.setAssetsRoot(root.string());
        window.loadEntityDefinitions();
        REQUIRE(window.entityDefinitions());
        const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
        REQUIRE(r.version);
        doc::VersionEditor ed(r.version);
        core::Entity w;
        w.id = "w";
        w.classname = "worldspawn";
        w.brushes.push_back(core::Brush::makeBox("a", {0, 0, 0}, {4, 2, 3}, "dev/grey"));
        REQUIRE(ed.addEntity(w));
        core::Entity g;
        g.id = "g1";
        g.classname = "logic_graph";
        g.keyvalues["graph"] = "scripts/a.rgraph.json";
        g.keyvalues["var_speed"] = "2.5";
        REQUIRE(ed.addEntity(g));
        const auto v = ed.finish();
        REQUIRE(v);
        window.setDocument(v, true);
        window.selection().select(doc::SelRef::entity("g1"));
        window.details()->refreshNow();
    }
};

} // namespace

TEST_CASE("graph vars: the exposed variables become typed rows and unknown var_ keys become stale") {
    std::string id;
    DocPtr d = varDoc(id);
    const tools::DetailsForm f = formFor(d, id, [](const std::string&) { return fixedVars(); });
    REQUIRE(f.mode == tools::DetailsForm::Mode::Entity);

    const int graphVars = sectionIndex(f, "Graph variables");
    REQUIRE(graphVars >= 0);
    CHECK(graphVars > sectionIndex(f, "Properties"));        // after the class's typed keys
    CHECK(graphVars < sectionIndex(f, "Other keyvalues"));   // before the other keyvalues

    const DetailsRow* speed = rowOf(f, "speed");
    REQUIRE(speed);
    CHECK(speed->kind == RowKind::Real);
    CHECK(speed->value == "2.5");
    CHECK(speed->tip == "float variable of scripts/a.rgraph.json");
    CHECK(speed->changed);
    CHECK(speed->resettable);
    CHECK(speed->reset.remove);
    CHECK(speed->resetLabel == "Back to the graph's default (1.0)");
    CHECK(speed->edit.kind == DetailsEdit::Kind::KeyvalueNumber);
    CHECK(speed->edit.key == "var_speed");

    const DetailsRow* open = rowOf(f, "open");
    REQUIRE(open);
    CHECK(open->kind == RowKind::Check);
    CHECK(open->checked);                    // the default "true"
    CHECK_FALSE(open->changed);
    CHECK_FALSE(open->resettable);           // the key is not set
    CHECK(open->edit.kind == DetailsEdit::Kind::KeyvalueBool);

    const DetailsRow* count = rowOf(f, "count");
    REQUIRE(count);
    CHECK(count->kind == RowKind::Integer);
    CHECK(count->value == "0");              // the type's zero value
    CHECK_FALSE(count->changed);

    const DetailsRow* label = rowOf(f, "label");
    REQUIRE(label);
    CHECK(label->kind == RowKind::Text);
    CHECK(label->value == "door");           // the default without its surrounding quotes
    CHECK_FALSE(label->changed);

    const DetailsRow* pos = rowOf(f, "pos");
    REQUIRE(pos);
    CHECK(pos->kind == RowKind::Text);
    CHECK(pos->tip.find("does not read") != std::string::npos);

    const int stale = sectionIndex(f, "Stale graph variables");
    REQUIRE(stale >= 0);
    CHECK(stale > graphVars);
    const DetailsRow* old = rowOf(f, "var_old");
    REQUIRE(old);
    CHECK(old->kind == RowKind::KeyValue);
    CHECK(old->value == "1");
    CHECK(old->tip == "scripts/a.rgraph.json has no variable old");
    CHECK(old->reset.remove);
    CHECK(old->resettable);
    CHECK(old->resetLabel == "Remove the key");

    // the var_* keys of the two sections are not repeated under "Other keyvalues"
    const auto other = rowsAfter(f, "Other keyvalues");
    CHECK(std::find(other.begin(), other.end(), "var_speed") == other.end());
    CHECK(std::find(other.begin(), other.end(), "var_old") == other.end());
}

TEST_CASE("graph vars: a graph that cannot be read changes nothing") {
    std::string id;
    DocPtr d = varDoc(id);
    const tools::DetailsForm f = formFor(d, id, [](const std::string&) { return std::optional<std::vector<tools::GraphVar>>{}; });
    CHECK(sectionIndex(f, "Graph variables") < 0);
    CHECK(sectionIndex(f, "Stale graph variables") < 0);
    const DetailsRow* speed = rowOf(f, "var_speed");
    REQUIRE(speed);
    CHECK(speed->kind == RowKind::KeyValue);   // the plain keyvalue row as before
    CHECK(speed->value == "2.5");
    const auto other = rowsAfter(f, "Other keyvalues");
    CHECK(std::find(other.begin(), other.end(), "var_speed") != other.end());
    CHECK(std::find(other.begin(), other.end(), "var_old") != other.end());
}

TEST_CASE("graph vars: edits write the keyvalue and the reset removes it") {
    std::string id;
    DocPtr d = varDoc(id);
    const tools::DetailsForm f = formFor(d, id, [](const std::string&) { return fixedVars(); });

    EditValue off;   // the open checkbox off writes var_open = "0"
    off.checked = false;
    const auto r1 = tools::applyDetailsEdit(d, &graphDefs(), rowOf(f, "open")->edit, off);
    INFO(r1.error);
    REQUIRE(r1.ok());

    EditValue three;   // speed 3 writes "3"
    three.number = 3;
    const auto r2 = tools::applyDetailsEdit(r1.version, &graphDefs(), rowOf(f, "speed")->edit, three);
    INFO(r2.error);
    REQUIRE(r2.ok());

    const auto r3 = tools::applyDetailsEdit(r2.version, &graphDefs(), rowOf(f, "speed")->reset, {});   // the reset removes var_speed
    INFO(r3.error);
    REQUIRE(r3.ok());

    const int i = r3.version->findEntity(id);
    REQUIRE(i >= 0);
    const core::Entity& e = r3.version->entities[static_cast<size_t>(i)]->typed;
    CHECK(e.keyvalues.at("var_open") == "0");
    CHECK(e.keyvalues.count("var_speed") == 0);
    CHECK(e.keyvalues.at("var_old") == "1");
}

TEST_CASE("graph vars: a graph without exposed variables notes it and every var_ key is stale") {
    std::string id;
    DocPtr d = varDoc(id);
    const tools::DetailsForm f = formFor(d, id, [](const std::string&) { return std::vector<tools::GraphVar>{}; });
    const int graphVars = sectionIndex(f, "Graph variables");
    REQUIRE(graphVars >= 0);
    bool noted = false;
    for (size_t i = static_cast<size_t>(graphVars) + 1; i < f.rows.size() && f.rows[i].kind != RowKind::Section; ++i)
        if (f.rows[i].kind == RowKind::Note && f.rows[i].label == "The graph has no exposed variables") noted = true;
    CHECK(noted);
    const auto stale = rowsAfter(f, "Stale graph variables");
    CHECK(std::find(stale.begin(), stale.end(), "var_speed") != stale.end());
    CHECK(std::find(stale.begin(), stale.end(), "var_old") != stale.end());
    const auto other = rowsAfter(f, "Other keyvalues");
    CHECK(std::find(other.begin(), other.end(), "var_speed") == other.end());
    CHECK(std::find(other.begin(), other.end(), "var_old") == other.end());
}

TEST_CASE("graph vars: the panel shows a row per exposed variable of the graph") {
    WithVars f;
    auto* speed = f.window.details()->findChild<QLineEdit*>("row:speed");
    REQUIRE(speed);
    CHECK(speed->text().toStdString() == "2.5");
    CHECK(f.window.details()->findChild<QLineEdit*>("row:secret") == nullptr);   // the non-exposed variable has no row
    auto* reset = f.window.details()->findChild<QPushButton*>("reset:speed");
    REQUIRE(reset);
    CHECK(reset->isEnabled());
    bool section = false;
    for (QLabel* l : f.window.details()->findChildren<QLabel*>())
        if (l->text() == "Graph variables") section = true;
    CHECK(section);
}
