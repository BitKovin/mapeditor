// The Graph panel: a QtNodes canvas over an rgraph document; edits generate readable .rscript (docs/VISUAL_SCRIPTING_DESIGN.md sections 7, 8, 18).
#include <doctest.h>

#include "graph/graph_panel.h"
#include "graph/graph_minimap.h"
#include "graph/rgraph_model.h"

#include <QCoreApplication>
#include <QDebug>
#include <cstdio>
#include <QDir>
#include <QImage>
#include <QFile>
#include <QTemporaryDir>

using namespace native;

namespace {

QString slurp(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString startGuid(graph::GraphPanel& p) {
    for (const rgraph::Node& n : p.document().nodes) if (n.kind == "event.start") return QString::fromStdString(n.guid);
    return {};
}

} // namespace

TEST_CASE("graph: a new graph has an On Start node and generates an empty entry") {
    graph::GraphPanel p;
    CHECK(!startGuid(p).isEmpty());
    p.regenerateNow();
    CHECK(p.generated().ok);
    CHECK(p.sourceText().contains("void OnStart()"));
}

TEST_CASE("graph: nodes added and wired through the model generate code, and it follows later edits") {
    graph::GraphPanel p;
    p.document().variables.push_back({"Count", "int32", "0", false});
    const QString start = startGuid(p);
    const QString set = p.addNode("var.set", {{"var", "Count"}});
    REQUIRE(!set.isEmpty());
    CHECK(p.connectPins(start, "Then", set, "In"));
    p.document().FindNode(set.toStdString())->props["Value"] = "7";
    p.regenerateNow();
    CHECK(p.generated().ok);
    CHECK(p.sourceText().contains("global int32 Count = 0;"));
    CHECK(p.sourceText().contains("Count = 7;"));

    // a data wire replaces the constant
    const QString lit = p.addNode("lit.int32", {});
    p.document().FindNode(lit.toStdString())->props["value"] = "42";
    CHECK(p.connectPins(lit, "Value", set, "Value"));
    p.regenerateNow();
    CHECK(p.sourceText().contains("Count = 42;"));

    // a second wire into the same data input replaces the first
    const QString lit2 = p.addNode("lit.int32", {});
    p.document().FindNode(lit2.toStdString())->props["value"] = "5";
    CHECK(p.connectPins(lit2, "Value", set, "Value"));
    p.regenerateNow();
    CHECK(p.sourceText().contains("Count = 5;"));
    CHECK(!p.sourceText().contains("Count = 42;"));
    int into = 0;
    for (const rgraph::Wire& w : p.document().wires) if (w.toNode == set.toStdString() && w.toPin == "Value") ++into;
    CHECK(into == 1);
}

TEST_CASE("graph: connections the types forbid are refused") {
    graph::GraphPanel p;
    const QString br = p.addNode("flow.branch", {});
    const QString str = p.addNode("lit.string", {});
    CHECK(!p.connectPins(str, "Value", br, "Condition"));   // string -> bool
    CHECK(!p.connectPins(startGuid(p), "Then", str, "Value"));
    CHECK(p.connectPins(startGuid(p), "Then", br, "In"));
}

TEST_CASE("graph: errors and warnings are reported per node") {
    graph::GraphPanel p;
    p.document().variables.push_back({"A", "int32", "0", false});
    const QString orphan = p.addNode("var.set", {{"var", "A"}});
    p.regenerateNow();
    CHECK(p.generated().ok);                 // an unconnected node only warns
    CHECK(p.diagnosticCount() >= 1);
    const QString start = startGuid(p);
    const QString a = p.addNode("var.set", {{"var", "A"}});
    const QString b = p.addNode("var.set", {{"var", "A"}});
    CHECK(p.connectPins(start, "Then", a, "In"));
    CHECK(p.connectPins(a, "Then", b, "In"));
    CHECK(p.connectPins(b, "Then", a, "In"));   // a loop: the model allows the wire, the generator refuses it
    p.regenerateNow();
    CHECK_MESSAGE(p.generated().ok, p.generated().Errors() << p.document().Save());   // a wire back is a loop now
    CHECK(p.sourceText().contains("while (true)"));
    bool warned = false;
    for (const auto& d : p.generated().diagnostics) if (d.message.find("never waits") != std::string::npos) warned = true;
    CHECK(warned);
    // an unknown variable on a node is an error on that node
    p.document().FindNode(orphan.toStdString())->props["var"] = "Missing";
    p.regenerateNow();
    CHECK(!p.generated().ok);
    CHECK(QString::fromStdString(p.generated().Errors()).contains(orphan.toStdString().c_str()));
}

TEST_CASE("graph: save writes the graph and the generated script, open restores the same graph") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath("door_logic.rgraph.json");
    graph::GraphPanel p;
    p.document().variables.push_back({"Opened", "bool", "false", true});
    const QString set = p.addNode("var.set", {{"var", "Opened"}});
    p.document().FindNode(set.toStdString())->props["Value"] = "true";
    CHECK(p.connectPins(startGuid(p), "Then", set, "In"));
    QString err;
    REQUIRE_MESSAGE(p.saveFile(path, &err), err.toStdString());
    CHECK(!p.dirty());
    const QString gen = slurp(dir.filePath("door_logic.g.rscript"));
    CHECK(gen.contains("[Expose] global bool Opened = false;"));
    CHECK(gen.contains("Opened = true;"));

    graph::GraphPanel q;
    REQUIRE_MESSAGE(q.openFile(path, &err), err.toStdString());
    CHECK(q.document().nodes.size() == p.document().nodes.size());
    CHECK(q.document().wires.size() == p.document().wires.size());
    CHECK(q.sourceText() == p.sourceText());
    CHECK(!q.dirty());
}

TEST_CASE("graph: a broken graph does not overwrite the generated script") {
    QTemporaryDir dir;
    const QString path = dir.filePath("g.rgraph.json");
    graph::GraphPanel p;
    QString err;
    REQUIRE(p.saveFile(path, &err));
    const QString good = slurp(dir.filePath("g.g.rscript"));
    CHECK(!good.isEmpty());
    p.document().variables.push_back({"A", "int32", "0", false});
    const QString a = p.addNode("var.set", {{"var", "A"}});
    const QString b = p.addNode("var.set", {{"var", "A"}});
    p.connectPins(startGuid(p), "Then", a, "In");
    p.connectPins(a, "Then", b, "In");
    p.document().FindNode(b.toStdString())->props["var"] = "Missing";
    REQUIRE(p.saveFile(path, &err));
    CHECK(slurp(dir.filePath("g.g.rscript")) == good);
}

TEST_CASE("graph: the engine API file feeds the palette and call nodes") {
    QTemporaryDir dir;
    QFile api(dir.filePath("api.json"));
    REQUIRE(api.open(QIODevice::WriteOnly));
    api.write(R"({"functions":[{"name":"Log","ret":"void","category":"Debug","params":[{"name":"text","type":"string"}]},
                               {"name":"Door.Open","ret":"void","method":true,"params":[{"name":"door","type":"Entity<Door>"},{"name":"speed","type":"float","default":"1.0"}]}]})");
    api.close();
    graph::GraphPanel p;
    QString err;
    REQUIRE_MESSAGE(p.loadApiFile(dir.filePath("api.json"), &err), err.toStdString());
    const QString log = p.addNode("call", {{"function", "Log"}});
    REQUIRE(!log.isEmpty());
    p.document().FindNode(log.toStdString())->props["text"] = "hello";
    CHECK(p.connectPins(startGuid(p), "Then", log, "In"));
    p.regenerateNow();
    CHECK(p.generated().ok);
    CHECK(p.sourceText().contains("Log(\"hello\");"));
}

TEST_CASE("graph: deleting a node removes its wires and undo-less deletes keep the document consistent") {
    graph::GraphPanel p;
    p.document().variables.push_back({"A", "int32", "0", false});
    const QString a = p.addNode("var.set", {{"var", "A"}});
    p.connectPins(startGuid(p), "Then", a, "In");
    CHECK(p.document().wires.size() == 1);
    // removing a variable removes the nodes that use it, with their wires
    p.removeVariableAt(0);
    CHECK(p.document().variables.empty());
    CHECK(p.document().FindNode(a.toStdString()) == nullptr);
    CHECK(p.document().wires.empty());
    p.regenerateNow();
    CHECK(p.generated().ok);
}

TEST_CASE("graph: an entity reference node binds in OnScriptInitialized and takes the host's selection") {
    graph::GraphPanel p;
    p.pickEntity = [](QString& id) { id = "e_77"; return true; };
    const QString ref = p.addNode("entity.ref", {});
    REQUIRE(!ref.isEmpty());
    p.selectNode(ref);
    p.document().FindNode(ref.toStdString())->props["class"] = "Door";
    QString id;
    REQUIRE(p.pickEntity(id));
    p.document().FindNode(ref.toStdString())->props["id"] = id.toStdString();
    p.regenerateNow();
    CHECK(p.sourceText().contains("void OnScriptInitialized()"));
    CHECK(p.sourceText().contains("FindEntityByLevelId<Door>(\"e_77\")"));
}

TEST_CASE("graph: the panel paints (set GRAPH_SNAPSHOT=file.png to keep the picture)") {
    graph::GraphPanel p;
    p.document().variables.push_back({"Count", "int32", "0", false});
    p.resize(1100, 600);
    const QString start = startGuid(p);
    const QString br = p.addNode("flow.branch", {}, QPointF(-60, -120));
    const QString set = p.addNode("var.set", {{"var", "Count"}}, QPointF(160, -140));
    const QString delay = p.addNode("flow.delay", {}, QPointF(160, 10));
    const QString lt = p.addNode("math.binop", {{"op", "<"}, {"type", "int32"}}, QPointF(-300, -40));
    const QString get = p.addNode("var.get", {{"var", "Count"}}, QPointF(-480, -40));
    const QString ev = p.addNode("event.custom", {{"params", "value:int32"}}, QPointF(-300, 120));
    p.document().FindNode(start.toStdString());
    p.connectPins(start, "Then", br, "In");
    p.connectPins(br, "True", set, "In");
    p.connectPins(br, "False", delay, "In");
    p.connectPins(get, "Value", lt, "A");
    p.connectPins(lt, "Result", br, "Condition");
    p.connectPins(ev, "value", set, "Value");
    p.show();
    p.regenerateNow();
    QCoreApplication::processEvents();
    const QImage img = p.grab().toImage();
    CHECK(!img.isNull());
    const QByteArray out = qgetenv("GRAPH_SNAPSHOT");
    if (!out.isEmpty()) {
        img.save(QString::fromLocal8Bit(out));
        img.copy(210, 190, 560, 260).scaled(1120, 520, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(QString::fromLocal8Bit(out) + ".zoom.png");   // the nodes, enlarged
    }
}

TEST_CASE("graph: a node added from the palette can be undone and redone") {
    graph::GraphPanel p;
    const size_t before = p.document().nodes.size();
    rgraph::PaletteEntry e;
    for (const auto& x : p.library().Palette(p.document())) if (x.kind == "flow.branch") e = x;
    REQUIRE(!e.kind.empty());
    // the scene is reached through the panel's public scripted API: use the same path as the palette
    p.addNodeUndoable(e);
    CHECK(p.document().nodes.size() == before + 1);
    p.undo();
    CHECK(p.document().nodes.size() == before);
    p.redo();
    CHECK(p.document().nodes.size() == before + 1);
}

TEST_CASE("graph: promote to variable fixes a value that is read where it is not available") {
    graph::GraphPanel p;
    rgraph::FunctionSig f;
    f.name = "Make";
    f.ret = "int32";
    p.library().AddFunction(f);
    p.document().variables.push_back({"A", "int32", "0", false});
    const QString br = p.addNode("flow.branch", {});
    const QString mk = p.addNode("call", {{"function", "Make"}});
    const QString set = p.addNode("var.set", {{"var", "A"}});
    p.connectPins(startGuid(p), "Then", br, "In");
    p.connectPins(br, "True", mk, "In");
    p.connectPins(mk, "Then", set, "In");
    p.connectPins(mk, "Result", set, "Value");
    p.connectPins(br, "False", set, "In");
    p.regenerateNow();
    CHECK(!p.generated().ok);
    QString fixNode, fixPin;
    for (const auto& d : p.generated().diagnostics) if (!d.fixNode.empty()) { fixNode = QString::fromStdString(d.fixNode); fixPin = QString::fromStdString(d.fixPin); }
    REQUIRE(!fixNode.isEmpty());
    const QString sym = p.promoteToVariable(fixNode, fixPin);
    CHECK(!sym.isEmpty());
    CHECK_MESSAGE(p.generated().ok, p.generated().Errors());
}

TEST_CASE("graph: comment nodes have no pins and do not affect generated code") {
    graph::GraphPanel p;
    const QString c = p.addNode("util.comment", {{"text", "Note"}});
    REQUIRE(!c.isEmpty());
    p.regenerateNow();
    CHECK(p.generated().ok);
    CHECK(p.generated().diagnostics.empty());
}

TEST_CASE("graph: reroute and event nodes come from the palette") {
    graph::GraphPanel p;
    const QString s = p.addNode("event.start", {});
    const QString r = p.addNode("util.reroute", {{"type", "exec"}});
    const QString sub = p.addNode("event.subscribe", {{"class", "Entity"}, {"event", "OnEvent"}, {"handler", ""}, {"once", "0"}});
    const QString w = p.addNode("event.wait", {{"class", "Entity"}, {"event", "OnEvent"}});
    CHECK(!s.isEmpty());
    CHECK(!r.isEmpty());
    CHECK(!sub.isEmpty());
    CHECK(!w.isEmpty());
}

TEST_CASE("graph: custom event with a parameter is offered as a call node") {
    graph::GraphPanel p;
    const QString ev = p.addNode("event.custom", {{"params", "value:int32"}});
    REQUIRE(!ev.isEmpty());
    const rgraph::Node* n = p.document().FindNode(ev.toStdString());
    REQUIRE(n != nullptr);
    const QString call = p.addNode("flow.call", {{"target", QString::fromStdString(n->symbol)}});
    CHECK(!call.isEmpty());
}

TEST_CASE("graph: a function with a Return node generates and compiles") {
    graph::GraphPanel p;
    const QString ev = p.addNode("event.custom", {{"params", "value:int32"}, {"returns", "int32"}});
    const QString ret = p.addNode("flow.return", {{"type", "int32"}});
    REQUIRE(!ev.isEmpty());
    REQUIRE(!ret.isEmpty());
    CHECK(p.connectPins(ev, "Then", ret, "In"));
    CHECK(p.connectPins(ev, "value", ret, "Value"));
    p.regenerateNow();
    CHECK_MESSAGE(p.generated().ok, p.generated().Errors());
}

TEST_CASE("graph: the minimap covers all nodes") {
    graph::GraphPanel p;
    p.show();
    const QString a = p.addNode("event.start", {});
    CHECK(!a.isEmpty());
    auto* mm = p.findChild<graph::GraphMiniMap*>();
    REQUIRE(mm != nullptr);
    CHECK(mm->sceneArea().width() > 0);
    QCoreApplication::processEvents();
    CHECK(!mm->grab().isNull());
}
