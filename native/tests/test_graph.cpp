// The Graph panel: a QtNodes canvas over an rgraph document; edits generate readable .rscript (docs/VISUAL_SCRIPTING_DESIGN.md sections 7, 8, 18).
#include <doctest.h>

#include "graph/graph_panel.h"
#include "graph/graph_minimap.h"
#include "graph/graph_layout.h"
#include "graph/graph_scene.h"
#include "graph/palette_widget.h"
#include "graph/rgraph_model.h"

#include <QCoreApplication>
#include <QGraphicsView>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QMimeData>
#include <QDropEvent>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <QDebug>
#include <cstdio>
#include <QDir>
#include <QImage>
#include <QPainter>
#include <QRegularExpression>
#include <set>
#include <QFile>
#include <QFileInfo>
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


TEST_CASE("graph: the panel paints (set GRAPH_SNAPSHOT=file.png to keep the picture)") {
    graph::GraphPanel p;
    p.document().variables.push_back({"Count", "int32", "0", false});
    p.resize(1100, 600);
    const QString start = startGuid(p);
    const QString br = p.addNode("flow.branch", {}, QPointF(170, 0));
    const QString set = p.addNode("var.set", {{"var", "Count"}}, QPointF(420, -50));
    const QString delay = p.addNode("flow.delay", {}, QPointF(420, 70));
    const QString lt = p.addNode("math.binop", {{"op", "<"}, {"type", "int32"}}, QPointF(20, 110));
    const QString get = p.addNode("var.get", {{"var", "Count"}}, QPointF(-120, 110));
    const QString ev = p.addNode("event.custom", {{"params", "value:int32"}}, QPointF(60, 220));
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
        img.copy(215, 150, 560, 330).scaled(1120, 660, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(QString::fromLocal8Bit(out) + ".zoom.png");   // the nodes, enlarged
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

TEST_CASE("graph: node gallery (set GRAPH_GALLERY=dir to render every node kind on its own)") {
    rgraph::Document doc;
    rgraph::Library lib;
    auto fn = [&](const char* name, const char* ret, std::vector<rgraph::FunctionSig::Param> params, bool latent, bool pure, bool method) {
        rgraph::FunctionSig f;
        f.name = name; f.ret = ret; f.params = std::move(params); f.latent = latent; f.pure = pure; f.method = method;
        lib.AddFunction(f);
    };
    fn("Print", "void", {{"message", "string", "\"\""}}, false, false, false);
    fn("Door.Open", "void", {{"self", "Door", ""}, {"speed", "float", "1.0"}}, false, false, true);
    fn("Door.IsOpen", "bool", {{"self", "Door", ""}}, false, true, true);
    fn("Entity.MoveTo", "bool", {{"self", "Entity", ""}, {"target", "vec3", ""}, {"seconds", "float", "2.0"}}, true, false, true);
    fn("RandomRange", "int32", {{"min", "int32", "0"}, {"max", "int32", "10"}}, false, true, false);
    doc.variables.push_back({"Count", "int32", "0", false});
    doc.variables.push_back({"Speed", "float", "1.0", false});
    doc.variables.push_back({"Armed", "bool", "false", false});
    rgraph::Node target;
    target.guid = doc.NewGuid(); target.kind = "event.custom"; target.title = "Fire"; target.symbol = "Fire"; target.props = {{"params", "power:float"}};
    target.x = -5000;   // the call target stays out of the pictures
    doc.nodes.push_back(target);
    graph::RGraphModel model(doc, lib);
    graph::GraphScene scene(model);
    const QByteArray outDir = qgetenv("GRAPH_GALLERY");
    // one node per kind (math only a few operators)
    std::vector<rgraph::PaletteEntry> entries;
    std::set<std::string> seen;
    for (const auto& e : lib.Palette(doc)) {
        std::string key = e.kind;
        if (e.kind == "math.binop") { if (e.title != "Add (int32)" && e.title != "Less (float)" && e.title != "And") continue; key += e.title; }
        else if (e.kind == "flow.return" || e.kind == "util.reroute" || e.kind == "math.select" || e.kind == "math.neg") key += e.props.count("type") ? e.props.at("type") : "";
        else key += e.title;
        if (e.kind == "flow.return" && key != "flow.returnint32") continue;
        if (e.kind == "util.reroute" && key != "util.rerouteexec" && key != "util.reroutefloat") continue;
        if ((e.kind == "math.select" || e.kind == "math.neg") && e.props.at("type") != "int32") continue;
        if (!seen.insert(key).second) continue;
        entries.push_back(e);
    }
    const double scale = 3.0;
    std::vector<QImage> shots;
    for (const auto& e : entries) {
        const QtNodes::NodeId id = model.addPaletteNode(e, QPointF(0, 0));
        REQUIRE(id != QtNodes::InvalidNodeId);
        QCoreApplication::processEvents();
        const QSize sz = scene.nodeGeometry().size(id);
        CHECK(sz.width() >= 20);
        CHECK(sz.height() >= 12);
        // every pin sits inside the node and no two pins of one side overlap
        for (QtNodes::PortType t : {QtNodes::PortType::In, QtNodes::PortType::Out}) {
            const unsigned n = model.nodeData(id, t == QtNodes::PortType::In ? QtNodes::NodeRole::InPortCount : QtNodes::NodeRole::OutPortCount).toUInt();
            double lastY = -100;
            for (unsigned i = 0; i < n; ++i) {
                const QPointF pp = scene.nodeGeometry().portPosition(id, t, i);
                CHECK_MESSAGE(QRectF(QPointF(0, 0), QSizeF(sz)).contains(pp), e.title);
                CHECK_MESSAGE(pp.y() - lastY >= 20.0, e.title);
                lastY = pp.y();
                CHECK(scene.nodeGeometry().checkPortHit(id, t, pp) == i);
            }
        }
        if (!outDir.isEmpty()) {
            const QRectF src = QRectF(QPointF(0, 0), QSizeF(sz)).adjusted(-16, -16, 16, 16);
            QImage img((src.size() * scale).toSize(), QImage::Format_ARGB32_Premultiplied);
            img.fill(graph::look::canvas());
            QPainter painter(&img);
            painter.setRenderHint(QPainter::Antialiasing);
            scene.render(&painter, QRectF(QPointF(0, 0), src.size() * scale), src);
            painter.end();
            QString name = QString::fromStdString(e.title).replace(QRegularExpression("[^A-Za-z0-9]+"), "_");
            img.save(QString::fromLocal8Bit(outDir) + "/node_" + name + ".png");
            shots.push_back(img);
        }
        model.deleteNode(id);
    }
    if (!shots.empty()) {   // contact sheet: all nodes in rows of four
        const int cols = 4, cellW = 760, pad = 12;
        int y = pad, rowH = 0, x = pad, col = 0;
        std::vector<QPoint> at;
        for (const QImage& s : shots) {
            if (col == cols) { col = 0; x = pad; y += rowH + pad; rowH = 0; }
            at.push_back(QPoint(x, y));
            x += cellW;
            rowH = std::max(rowH, s.height());
            ++col;
        }
        QImage sheet(cols * cellW + pad, y + rowH + pad, QImage::Format_ARGB32_Premultiplied);
        sheet.fill(graph::look::canvas());
        QPainter painter(&sheet);
        for (size_t i = 0; i < shots.size(); ++i) painter.drawImage(at[i], shots[i]);
        painter.end();
        sheet.save(QString::fromLocal8Bit(outDir) + "/gallery.png");
    }
}

TEST_CASE("graph: comment boxes are resizable backdrops") {
    rgraph::Document doc;
    rgraph::Library lib;
    graph::RGraphModel model(doc, lib);
    graph::GraphScene scene(model);
    rgraph::PaletteEntry e;
    for (const auto& pe : lib.Palette(doc)) if (pe.kind == "util.comment") e = pe;
    REQUIRE(e.kind == "util.comment");
    const QtNodes::NodeId id = model.addPaletteNode(e, QPointF(0, 0));
    CHECK((model.nodeFlags(id) & QtNodes::NodeFlag::Backdrop));
    CHECK((model.nodeFlags(id) & QtNodes::NodeFlag::Resizable));
    auto& geo = scene.nodeGeometry();
    const QSize before = geo.size(id);
    CHECK(before.width() >= 120);
    CHECK(before.height() > 60);
    geo.resizeBy(id, QPointF(100, 60));
    CHECK(geo.size(id) == before + QSize(100, 60));
    geo.resizeBy(id, QPointF(-5000, -5000));   // clamps to a minimum
    CHECK(geo.size(id) == QSize(120, 48));
    const QRect h = geo.resizeHandleRect(id);
    CHECK(h.right() <= geo.size(id).width());
    CHECK(h.bottom() <= geo.size(id).height());
    // the box survives save and load
    const auto json = model.saveNode(id);
    CHECK(json["props"].toObject()["w"].toString() == "120");
    // regular nodes are neither
    rgraph::PaletteEntry s;
    for (const auto& pe : lib.Palette(doc)) if (pe.kind == "event.start") s = pe;
    const QtNodes::NodeId sid = model.addPaletteNode(s, QPointF(0, 0));
    CHECK(model.nodeFlags(sid) == QtNodes::NodeFlags(QtNodes::NodeFlag::NoFlags));
}

TEST_CASE("graph: collapsed subgraphs show boundary wires as pins and generate the same code") {
    rgraph::Document doc;
    rgraph::Library lib;
    doc.variables.push_back({"N", "int32", "0", false});
    graph::RGraphModel model(doc, lib);
    graph::GraphScene scene(model);
    auto add = [&](const char* kind, std::map<std::string, std::string> props = {}) {
        rgraph::PaletteEntry e;
        for (const auto& pe : lib.Palette(doc)) if (pe.kind == kind && (props.empty() || pe.props == props)) { e = pe; break; }
        REQUIRE(e.kind == kind);
        return model.addPaletteNode(e, QPointF(0, 0));
    };
    const auto start = add("event.start");
    const auto branch = add("flow.branch");
    const auto set = add("var.set", {{"var", "N"}});
    REQUIRE(start != QtNodes::InvalidNodeId);
    const auto g = [&](QtNodes::NodeId id) { return model.guidOf(id); };
    doc.wires.push_back({g(start), "Then", g(branch), "In"});
    doc.wires.push_back({g(branch), "True", g(set), "In"});
    const auto before = rgraph::Generate(doc, lib);
    REQUIRE_MESSAGE(before.ok, before.Errors());
    const size_t visibleBefore = model.allNodeIds().size();
    const size_t wiresBefore = doc.wires.size();

    const QtNodes::NodeId sg = model.collapse({g(branch), g(set)});
    REQUIRE(sg != QtNodes::InvalidNodeId);
    CHECK(model.allNodeIds().size() == visibleBefore - 2 + 1);
    CHECK(model.pinsOf(sg, true).size() == 1);    // the wire from On Start enters at Branch.In
    CHECK(model.pinsOf(sg, false).size() == 0);
    CHECK(model.allConnectionIds(sg).size() == 1);
    CHECK(doc.wires.size() == wiresBefore);       // the document is untouched
    const auto during = rgraph::Generate(doc, lib);
    CHECK(during.source == before.source);        // generation ignores the grouping
    CHECK(during.diagnostics.size() == before.diagnostics.size());
    // the scene drew one node and one wire
    int nodes = 0;
    for (QGraphicsItem* it : scene.items()) if (qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it)) ++nodes;
    CHECK(nodes == int(visibleBefore - 1));
    // the layout reserves no value boxes and fits its pins
    const auto L = graph::layoutNode(model, sg);
    CHECK(L.subtitle == "2 nodes");

    // ungroup: members come back with their wires
    model.deleteNode(sg);
    CHECK(model.allNodeIds().size() == visibleBefore);
    CHECK(doc.wires.size() == wiresBefore);
    CHECK(model.allConnectionIds(model.idOf(g(branch))).size() == 2);
    CHECK(rgraph::Generate(doc, lib).source == before.source);
}

TEST_CASE("graph: Place in level hands the host the logic_graph keyvalues") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    graph::GraphPanel p;
    p.document().variables.push_back({"Speed", "float", "2.5", true});
    p.document().variables.push_back({"Hidden", "int32", "7", false});
    p.addNode(QStringLiteral("event.start"));
    p.regenerateNow();
    QString err;
    CHECK_FALSE(p.placeInLevelNow(&err));   // no level attached
    std::vector<std::pair<std::string, std::string>> got;
    p.placeInLevel = [&got](const std::vector<std::pair<std::string, std::string>>& kv) { got = kv; return true; };
    CHECK_FALSE(p.placeInLevelNow(&err));   // not saved yet: the entity names the script file
    const QString path = dir.filePath(QStringLiteral("door_logic.rgraph.json"));
    REQUIRE(p.saveFile(path, &err));
    CHECK(p.placeInLevelNow(&err));
    REQUIRE(got.size() == 2);
    CHECK(got[0].first == "graph");
    CHECK(got[0].second == "scripts/door_logic.rgraph.json");   // the entity names the graph file, never the compiled script
    QTemporaryDir game;
    REQUIRE(game.isValid());
    CHECK(p.publishScript(game.path(), &err));
    CHECK(QFileInfo::exists(game.filePath(QStringLiteral("scripts/door_logic.g.rscript"))));
    CHECK(QFileInfo::exists(game.filePath(QStringLiteral("scripts/door_logic.rgraph.json"))));   // a graph saved elsewhere is copied into the game folder
    CHECK(got[1].first == "var_Speed");
    CHECK(got[1].second == "2.5");   // only exposed variables travel
}

TEST_CASE("graph: runtime faults from the game show up as errors on their nodes") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    graph::GraphPanel p;
    const QString start = p.addNode(QStringLiteral("event.start"));
    REQUIRE_FALSE(start.isEmpty());
    p.regenerateNow();
    const int before = p.diagnosticCount();
    QFile f(dir.filePath(QStringLiteral("g.g.rscript.faults.json")));
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(QByteArray("[{\"node\":\"") + start.toUtf8() + "\",\"line\":7,\"message\":\"division by zero\"},{\"node\":\"gone\",\"line\":9,\"message\":\"x\"}]");
    f.close();
    QString err;
    CHECK(p.loadFaultsFile(f.fileName(), &err) == 2);
    CHECK(p.faultCount() == 2);
    p.regenerateNow();   // the faults survive regeneration
    CHECK(p.faultCount() == 2);
    p.clearFaults();
    CHECK(p.faultCount() == 0);
    CHECK(p.diagnosticCount() == before);
    CHECK(p.loadFaultsFile(dir.filePath(QStringLiteral("missing.json")), &err) == -1);
}

TEST_CASE("graph: an execution trace from the game lists how often nodes ran") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    graph::GraphPanel p;
    const QString start = p.addNode(QStringLiteral("event.start"));
    REQUIRE_FALSE(start.isEmpty());
    p.regenerateNow();
    const int before = p.diagnosticCount();
    QFile f(dir.filePath(QStringLiteral("g.g.rscript.trace.json")));
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(QByteArray("{\"") + start.toUtf8() + "\":3,\"gone\":9}");
    f.close();
    QString err;
    CHECK(p.loadTraceFile(f.fileName(), &err) == 1);   // the deleted node is skipped
    CHECK(p.traceCount() == 1);
    CHECK(p.diagnosticCount() == before);              // a trace is not a diagnostic
    CHECK(p.loadTraceFile(dir.filePath(QStringLiteral("missing.json")), &err) == -1);
}

// Manual end-to-end loop with the real game (skipped unless the variables are set):
//   GRAPH_E2E_WORK=<dir> GRAPH_E2E_PUBLISH=<GameData>   builds a graph and publishes its traced script to <GameData>/scripts/e2e.g.rscript
//   (the game runs a level whose logic_graph entity names that script), then
//   GRAPH_E2E_WORK=<dir> GRAPH_E2E_CHECK=<GameData>     loads the graph and the trace file the game wrote.
TEST_CASE("graph: end to end with the game - publish") {
    const QByteArray work = qgetenv("GRAPH_E2E_WORK"), game = qgetenv("GRAPH_E2E_PUBLISH");
    if (work.isEmpty() || game.isEmpty()) return;
    graph::GraphPanel p;
    p.document().variables.push_back({"A", "int32", "0", false});
    p.document().variables.push_back({"B", "int32", "0", false});
    p.document().variables.push_back({"C", "int32", "0", false});
    p.document().variables.push_back({"Zero", "int32", "0", false});
    const QString start = startGuid(p);
    const QString a = p.addNode("var.set", {{"var", "A"}});
    const QString b = p.addNode("var.set", {{"var", "B"}});
    REQUIRE(p.connectPins(start, "Then", a, "In"));
    REQUIRE(p.connectPins(a, "Then", b, "In"));
    const QString c = p.addNode("var.set", {{"var", "C"}});   // C = 1 / Zero faults at run time
    const QString div = p.addNode("math.binop", {{"op", "/"}, {"type", "int32"}});
    const QString zero = p.addNode("var.get", {{"var", "Zero"}});
    REQUIRE(p.connectPins(b, "Then", c, "In"));
    REQUIRE(p.connectPins(div, "Result", c, "Value"));
    REQUIRE(p.connectPins(zero, "Value", div, "B"));
    p.document().FindNode(div.toStdString())->props["A"] = "1";
    { QFile f(QDir(work).filePath("e2e.faultnode")); if (f.open(QIODevice::WriteOnly)) f.write(c.toUtf8()); }
    p.document().FindNode(a.toStdString())->props["Value"] = "7";
    p.document().FindNode(b.toStdString())->props["Value"] = "8";
    QString err;
    REQUIRE_MESSAGE(p.saveFile(QDir(work).filePath("e2e.rgraph.json"), &err), err.toStdString());
    REQUIRE_MESSAGE(p.publishScript(QString::fromUtf8(game), &err), err.toStdString());
    CHECK(p.generated().ok);
}

TEST_CASE("graph: end to end with the game - trace") {
    const QByteArray work = qgetenv("GRAPH_E2E_WORK"), game = qgetenv("GRAPH_E2E_CHECK");
    if (work.isEmpty() || game.isEmpty()) return;
    graph::GraphPanel p;
    QString err;
    REQUIRE_MESSAGE(p.openFile(QDir(work).filePath("e2e.rgraph.json"), &err), err.toStdString());
    p.gameRoot = [game] { return QString::fromUtf8(game); };
    const int n = p.loadTraceFile(QDir(QString::fromUtf8(game)).filePath("scripts/e2e.g.rscript.trace.json"), &err);
    INFO(err.toStdString());
    CHECK(n == 3);   // the three Set nodes ran (an event node has no statement of its own)
    CHECK(p.traceCount() == 3);
    // the fault of the divide by zero is on the Set node that stores it
    QFile fn(QDir(work).filePath("e2e.faultnode"));
    REQUIRE(fn.open(QIODevice::ReadOnly));
    const QString faultNode = QString::fromUtf8(fn.readAll());
    CHECK(p.loadFaultsFile(QDir(QString::fromUtf8(game)).filePath("scripts/e2e.g.rscript.faults.json"), &err) == 1);
    CHECK(p.faultCount() == 1);
    CHECK(p.faultNodeGuid(0) == faultNode);
}

// Real mouse input on a shown panel: double-click a palette entry, drag a wire from an output port to an input port.
TEST_CASE("graph: the mouse adds a node from the palette and drags a wire between two pins") {
    graph::GraphPanel p;
    p.resize(1100, 700);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    const QString start = p.addNode("event.start");
    REQUIRE(!start.isEmpty());
    // palette: expand the tree and double-click "Branch"
    auto* tree = p.findChild<QTreeWidget*>();
    REQUIRE(tree);
    tree->expandAll();
    QCoreApplication::processEvents();
    const auto found = tree->findItems(QStringLiteral("Branch"), Qt::MatchContains | Qt::MatchRecursive);
    REQUIRE(!found.isEmpty());
    const size_t nodesBefore = p.document().nodes.size();
    tree->scrollToItem(found.first());
    QCoreApplication::processEvents();
    const QPoint at = tree->visualItemRect(found.first()).center();
    INFO("item ", found.first()->text(0).toStdString(), " at ", at.x(), ",", at.y(), " viewport ", tree->viewport()->width(), "x", tree->viewport()->height());
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, at);
    QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, at);
    QCoreApplication::processEvents();
    CHECK(p.document().nodes.size() == nodesBefore + 1);
    // the wire: from On Start's exec output to the new Branch's exec input, both located through the node geometry
    auto* view = p.findChild<QGraphicsView*>();
    REQUIRE(view);
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    REQUIRE(scene);
    view->fitInView(scene->itemsBoundingRect().adjusted(-60, -60, 60, 60), Qt::KeepAspectRatio);
    QCoreApplication::processEvents();
    const rgraph::Document& doc = p.document();
    const rgraph::Node* branch = nullptr;
    for (const rgraph::Node& n : doc.nodes) if (n.kind == "flow.branch") branch = &n;
    REQUIRE(branch);
    auto& model = scene->graphModel();
    QtNodes::NodeId startId = QtNodes::InvalidNodeId, branchId = QtNodes::InvalidNodeId;
    auto* rg = dynamic_cast<graph::RGraphModel*>(&model);
    REQUIRE(rg);
    startId = rg->idOf(start.toStdString());
    branchId = rg->idOf(branch->guid);
    REQUIRE(startId != QtNodes::InvalidNodeId);
    REQUIRE(branchId != QtNodes::InvalidNodeId);
    view->fitInView(scene->itemsBoundingRect().adjusted(-60, -60, 60, 60), Qt::KeepAspectRatio);
    QCoreApplication::processEvents();
    const auto portPoint = [&](QtNodes::NodeId id, QtNodes::PortType t, QtNodes::PortIndex i) {
        const QPointF pos = model.nodeData(id, QtNodes::NodeRole::Position).toPointF();
        return view->mapFromScene(pos + scene->nodeGeometry().portPosition(id, t, i));
    };
    CHECK((std::abs(doc.FindNode(start.toStdString())->x - branch->x) >= 30 || std::abs(doc.FindNode(start.toStdString())->y - branch->y) >= 30));   // the new node does not sit on On Start
    const QPoint from = portPoint(startId, QtNodes::PortType::Out, 0);
    const QPoint to = portPoint(branchId, QtNodes::PortType::In, 0);
    INFO("from ", from.x(), ",", from.y(), " to ", to.x(), ",", to.y(), " viewport ", view->viewport()->width(), "x", view->viewport()->height(), " items ", scene->items().size());
    QTest::mouseMove(view->viewport(), from);
    QCoreApplication::processEvents();
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, from);
    QCoreApplication::processEvents();
    for (int i = 1; i <= 8; ++i)
    { QTest::mouseMove(view->viewport(), from + (to - from) * i / 8); QCoreApplication::processEvents(); }
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, to);
    QCoreApplication::processEvents();
    CHECK(p.document().wires.size() == 1);
    p.regenerateNow();
    CHECK(p.generated().ok);
}

TEST_CASE("graph: the panel loads GameData/script_api.json by itself and reloads it when the game rewrites it") {
    QTemporaryDir game;
    REQUIRE(game.isValid());
    const auto write = [&](const char* body) {
        QFile f(game.filePath("script_api.json"));
        REQUIRE(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(body);
        f.close();
    };
    graph::GraphPanel p;
    CHECK_FALSE(p.refreshApi());   // no game folder known
    p.gameRoot = [&game] { return game.path(); };
    CHECK_FALSE(p.refreshApi());   // the game has not written the file yet
    write(R"({"functions":[{"name":"Alpha","ret":"void","category":"Debug","params":[]}]})");
    CHECK(p.refreshApi());
    CHECK_FALSE(p.refreshApi());   // unchanged: nothing to do
    CHECK(!p.addNode("call", {{"function", "Alpha"}}).isEmpty());
    write(R"({"functions":[{"name":"Alpha","ret":"void","category":"Debug","params":[]},{"name":"Beta","ret":"void","category":"Debug","params":[]}]})");
    CHECK(p.refreshApi());          // outdated: loaded again
    CHECK(!p.addNode("call", {{"function", "Beta"}}).isEmpty());
}

TEST_CASE("graph: a graph that already lives in the game folder keeps its place; the entity names that file") {
    QTemporaryDir game;
    REQUIRE(game.isValid());
    QDir(game.path()).mkpath(QStringLiteral("scripts/level"));
    graph::GraphPanel p;
    p.gameRoot = [&game] { return game.path(); };
    p.addNode(QStringLiteral("event.start"));
    p.regenerateNow();
    QString err;
    const QString path = game.filePath(QStringLiteral("scripts/level/test_graph.rgraph.json"));
    REQUIRE_MESSAGE(p.saveFile(path, &err), err.toStdString());
    const auto kv = p.levelKeyvalues();
    REQUIRE(!kv.empty());
    CHECK(kv.front().first == "graph");
    CHECK(kv.front().second == "scripts/level/test_graph.rgraph.json");
    CHECK(p.publishScript(game.path(), &err));
    CHECK(QFileInfo::exists(game.filePath(QStringLiteral("scripts/level/test_graph.g.rscript"))));   // beside the graph
    CHECK_FALSE(QFileInfo::exists(game.filePath(QStringLiteral("scripts/test_graph.g.rscript"))));   // not in a flat scripts/ folder
}

TEST_CASE("graph: an entity reference needs only the level id; the class and title come from the level") {
    graph::GraphPanel p;
    graph::EntityInfo gate{QStringLiteral("e_77"), QStringLiteral("func_door"), QStringLiteral("gate")};
    p.pickEntity = [&gate](graph::EntityInfo& info) { info = gate; return true; };
    p.findEntity = [&gate](const QString& id, graph::EntityInfo& info) { if (id != gate.levelId) return false; info = gate; return true; };
    // "add the selected entity": one click, everything filled in
    QString err;
    const QString ref = p.addSelectedEntity(&err);
    REQUIRE_MESSAGE(!ref.isEmpty(), err.toStdString());
    const rgraph::Node* n = p.document().FindNode(ref.toStdString());
    REQUIRE(n);
    CHECK(n->Prop("id") == "e_77");
    CHECK(n->Prop("class") == "Door");   // func_door is the script class Door
    CHECK(n->title == "gate");
    CHECK(p.addSelectedEntity(&err) == ref);   // the same entity again selects the node, no second one
    int refs = 0;
    for (const rgraph::Node& m : p.document().nodes) if (m.kind == "entity.ref") ++refs;
    CHECK(refs == 1);
    p.regenerateNow();
    CHECK(p.sourceText().contains("FindEntityByLevelId<Door>(\"e_77\")"));
    // an unknown class falls back to Entity
    p.applyEntityInfo(ref, graph::EntityInfo{QStringLiteral("e_9"), QStringLiteral("light_point"), QString()});
    CHECK(p.document().FindNode(ref.toStdString())->Prop("class") == "Entity");
    CHECK(p.document().FindNode(ref.toStdString())->title == "light_point");   // no name: the level class
    // nothing usable selected
    p.pickEntity = [](graph::EntityInfo&) { return false; };
    CHECK(p.addSelectedEntity(&err).isEmpty());
    CHECK(!err.isEmpty());
}

// Constants are edited on the node: a click on the check box toggles it, a click on a value box opens an editor over it.
TEST_CASE("graph: constants are edited right on the node") {
    graph::GraphPanel p;
    p.resize(1100, 700);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    p.document().variables.push_back({"N", "int32", "0", false});
    p.document().variables.push_back({"S", "string", "", false});
    const QString br = p.addNode("flow.branch", {});
    const QString setN = p.addNode("var.set", {{"var", "N"}});
    const QString setS = p.addNode("var.set", {{"var", "S"}});
    REQUIRE(!br.isEmpty());
    REQUIRE(p.connectPins(startGuid(p), "Then", setN, "In"));
    auto* view = p.findChild<QGraphicsView*>();
    REQUIRE(view);
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    REQUIRE(scene);
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    REQUIRE(rg);
    // spread the nodes out so none covers another, then fit them in view
    rg->setNodeData(rg->idOf(br.toStdString()), QtNodes::NodeRole::Position, QPointF(0, 0));
    rg->setNodeData(rg->idOf(setN.toStdString()), QtNodes::NodeRole::Position, QPointF(300, 0));
    rg->setNodeData(rg->idOf(setS.toStdString()), QtNodes::NodeRole::Position, QPointF(600, 0));
    view->fitInView(scene->itemsBoundingRect().adjusted(-40, -40, 40, 40), Qt::KeepAspectRatio);
    QCoreApplication::processEvents();
    const auto boxCentre = [&](const QString& guid, const char* pin) {
        const QtNodes::NodeId id = rg->idOf(guid.toStdString());
        const graph::NodeLayout L = graph::layoutNode(*rg, id);
        for (const graph::PinSlot& s : L.in)
            if (s.name == QLatin1String(pin)) return view->mapFromScene(rg->nodeData(id, QtNodes::NodeRole::Position).toPointF() + s.valueBox.center());
        return QPoint(-1, -1);
    };
    // a check box: one click toggles it
    const QPoint cb = boxCentre(br, "Condition");
    REQUIRE(cb.x() >= 0);
    const std::string before = p.document().FindNode(br.toStdString())->Prop("Condition", "false");
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, cb);
    QCoreApplication::processEvents();
    CHECK(p.document().FindNode(br.toStdString())->Prop("Condition", "false") != before);
    // a number: click, type, Enter
    const QPoint nb = boxCentre(setN, "Value");
    REQUIRE(nb.x() >= 0);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, nb);
    auto* edit = view->viewport()->findChildren<QLineEdit*>().last();
    REQUIRE(edit);
    QTest::keyClicks(edit, "42");
    QTest::keyClick(edit, Qt::Key_Return);
    QCoreApplication::processEvents();
    CHECK(p.document().FindNode(setN.toStdString())->Prop("Value") == "42");
    // an empty string constant has a box too
    const QPoint sb = boxCentre(setS, "Value");
    REQUIRE(sb.x() >= 0);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, sb);
    edit = view->viewport()->findChildren<QLineEdit*>().last();   // the previous editor may still wait for its deletion
    REQUIRE(edit);
    QTest::keyClicks(edit, "hello");
    QTest::keyClick(edit, Qt::Key_Return);
    QCoreApplication::processEvents();
    CHECK(p.document().FindNode(setS.toStdString())->Prop("Value") == "hello");
    p.regenerateNow();
    CHECK(p.sourceText().contains("N = 42;"));

}

TEST_CASE("graph: a wire dropped on empty space offers only nodes that fit the pin, and wires the chosen one") {
    graph::GraphPanel p;
    auto* view = p.findChild<QGraphicsView*>();
    REQUIRE(view);
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    REQUIRE(scene);
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    REQUIRE(rg);
    const QtNodes::NodeId start = rg->idOf(startGuid(p).toStdString());
    REQUIRE(start != QtNodes::InvalidNodeId);
    const auto outs = rg->pinsOf(start, false);
    size_t thenIdx = outs.size();
    for (size_t i = 0; i < outs.size(); ++i) if (outs[i].name == "Then") thenIdx = i;
    REQUIRE(thenIdx < outs.size());
    // an exec output: every offered node has an exec input, and the list is a strict subset of the palette
    const auto fit = p.entriesFor(start, QtNodes::PortType::Out, static_cast<QtNodes::PortIndex>(thenIdx));
    CHECK(!fit.empty());
    CHECK(fit.size() < p.library().Palette(p.document()).size());
    for (const auto& e : fit) {
        const rgraph::Node tmp = p.library().MakeNode(e, p.document());
        bool hasExecIn = false;
        for (const auto& pin : p.library().PinsOf(tmp, p.document())) if (pin.input && pin.IsExec()) hasExecIn = true;
        CHECK(hasExecIn);
    }
    // choosing one creates it at the drop point and wires it
    const auto it = std::find_if(fit.begin(), fit.end(), [](const rgraph::PaletteEntry& e) { return e.kind == "flow.branch"; });
    REQUIRE(it != fit.end());
    const QString g = p.addConnectedNode(*it, start, QtNodes::PortType::Out, static_cast<QtNodes::PortIndex>(thenIdx), QPointF(400, 100));
    REQUIRE(!g.isEmpty());
    CHECK(!rg->connections(start, QtNodes::PortType::Out, static_cast<QtNodes::PortIndex>(thenIdx)).empty());
    // a data input: only nodes with a convertible output are offered, none of them an event
    p.document().variables.push_back({"N", "int32", "0", false});
    const QString setN = p.addNode("var.set", {{"var", "N"}});
    const QtNodes::NodeId sid = rg->idOf(setN.toStdString());
    const auto ins = rg->pinsOf(sid, true);
    size_t valIdx = ins.size();
    for (size_t i = 0; i < ins.size(); ++i) if (ins[i].name == "Value") valIdx = i;
    REQUIRE(valIdx < ins.size());
    const auto feeders = p.entriesFor(sid, QtNodes::PortType::In, static_cast<QtNodes::PortIndex>(valIdx));
    CHECK(!feeders.empty());
    for (const auto& e : feeders) CHECK(e.kind != "event.start");
    const QString lit = p.addConnectedNode(feeders.front(), sid, QtNodes::PortType::In, static_cast<QtNodes::PortIndex>(valIdx), QPointF(0, 0));
    REQUIRE(!lit.isEmpty());
    CHECK(!rg->connections(sid, QtNodes::PortType::In, static_cast<QtNodes::PortIndex>(valIdx)).empty());
}

// Unreal's Level Blueprint flow, the way a person does it: select the door in the level, right-click, pick "On Opened", then pick "Close".
// Nothing is typed and the Node tab is never opened.
TEST_CASE("graph: the selected entity's events and functions are ready-made nodes") {
    graph::GraphPanel p;
    QTemporaryDir dir;
    {
        QFile f(dir.filePath("api.json"));
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(R"({"functions":[{"name":"Door.Open","ret":"void","method":true,"category":"Door","params":[{"name":"self","type":"Door"}]},
            {"name":"Door.Close","ret":"void","method":true,"category":"Door","params":[{"name":"self","type":"Door"}]},
            {"name":"Entity.Destroy","ret":"void","method":true,"category":"Entity","params":[{"name":"self","type":"Entity"}]},
            {"name":"Counter.Add","ret":"void","method":true,"category":"Counter","params":[{"name":"self","type":"Counter"}]}],
            "events":[{"class":"Door","name":"OnOpened","params":[]},{"class":"Counter","name":"OnReached","params":[]}]})");
    }
    QString err;
    REQUIRE_MESSAGE(p.loadApiFile(dir.filePath("api.json"), &err), err.toStdString());
    graph::EntityInfo gate{QStringLiteral("e_77"), QStringLiteral("func_door"), QStringLiteral("gate")};
    p.pickEntity = [&gate](graph::EntityInfo& info) { info = gate; return true; };
    QString open;
    const auto all = p.fullPalette(&open);
    CHECK(open == graph::GraphPanel::entityCategory(gate));
    std::vector<rgraph::PaletteEntry> mine;
    for (const auto& e : all) if (QString::fromStdString(e.category) == open) mine.push_back(e);
    REQUIRE(!all.empty());
    CHECK(QString::fromStdString(all.front().category) == open);   // the entity's section comes first
    const auto find = [&](const std::string& title) {
        for (const auto& e : mine) if (e.title == title) return e;
        return rgraph::PaletteEntry{};
    };
    CHECK(find("On Opened").kind == "event.entity");
    CHECK(find("Open").kind == "call");
    CHECK(find("Destroy").kind == "call");          // base Entity functions too
    CHECK(find("Add").kind.empty());                // not a Counter's
    CHECK(find("On Reached").kind.empty());
    // pick "On Opened", then "Close": the call gets a reference to the gate wired into its Target
    const QString ev = p.placeEntry(find("On Opened"), QPointF(0, 300));
    REQUIRE(!ev.isEmpty());
    const QString close = p.placeEntry(find("Close"), QPointF(300, 300));
    REQUIRE(!close.isEmpty());
    CHECK(p.document().FindNode(close.toStdString())->title == "Close");
    CHECK(p.connectPins(ev, "Then", close, "In"));
    int refs = 0;
    for (const rgraph::Node& m : p.document().nodes) if (m.kind == "entity.ref") { ++refs; CHECK(m.title == "gate"); }
    CHECK(refs == 1);
    const QString open2 = p.placeEntry(find("Open"), QPointF(300, 450));   // a second function reuses the reference
    refs = 0;
    for (const rgraph::Node& m : p.document().nodes) if (m.kind == "entity.ref") ++refs;
    CHECK(refs == 1);
    for (const rgraph::Node& m : p.document().nodes) CHECK(m.props.count("__ent_id") == 0);   // no editor-only props saved
    p.regenerateNow();
    CHECK(p.connectPins(close, "Then", open2, "In"));
    p.regenerateNow();
    CHECK_MESSAGE(p.diagnosticCount() == 0, p.sourceText().toStdString());
    const QString src = p.sourceText();
    CHECK(src.contains("FindEntityByLevelId<Door>(\"e_77\")"));
    CHECK(src.contains(".OnOpened.Subscribe("));
    CHECK(src.contains(".Close();"));
    (void)open2;
    // dragging off the gate's reference: its own events and functions first
    auto* view = p.findChild<QGraphicsView*>();
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    QtNodes::NodeId refId = QtNodes::InvalidNodeId;
    for (const rgraph::Node& m : p.document().nodes) if (m.kind == "entity.ref") refId = rg->idOf(m.guid);
    REQUIRE(refId != QtNodes::InvalidNodeId);
    QString cat;
    const auto fit = p.entriesFor(refId, QtNodes::PortType::Out, 0, &cat);
    REQUIRE(fit.size() >= 3);
    CHECK(cat == "gate");
    CHECK(fit[0].kind == "event.entity");
    bool openFirst = false;
    for (size_t i = 0; i < 4 && i < fit.size(); ++i) if (fit[i].title == "Open") openFirst = true;
    CHECK(openFirst);
}

// The map's own graph: no file dialog, no entity to place. It opens with the map, saves itself and writes the script the game runs.
TEST_CASE("graph: the level graph opens with the map and saves itself where the game finds it") {
    QTemporaryDir game;
    graph::GraphPanel p;
    p.gameRoot = [&game] { return game.path(); };
    QString level = QStringLiteral("e1m1");
    p.levelName = [&level] { return level; };
    p.resize(900, 600);
    p.show();   // the first look opens the map's graph
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    CHECK(p.isLevelGraph());
    CHECK(p.levelGraphPath() == QDir(game.path()).filePath("scripts/levels/e1m1.rgraph.json"));
    const QString d = p.addNode("flow.delay", {});
    REQUIRE(!d.isEmpty());
    REQUIRE(p.connectPins(startGuid(p), "Then", d, "In"));
    QTest::qWait(1500);   // autosave
    CHECK(QFileInfo::exists(QDir(game.path()).filePath("scripts/levels/e1m1.rgraph.json")));
    CHECK(QFileInfo::exists(QDir(game.path()).filePath("scripts/levels/e1m1.g.rscript")));
    // another map: its own graph, the first one stays on disk
    level = QStringLiteral("e1m2");
    p.levelChanged();
    CHECK(p.isLevelGraph());
    CHECK(p.document().nodes.size() == 1);   // a fresh graph with On Start
    level = QStringLiteral("e1m1");
    p.levelChanged();
    bool hasDelay = false;
    for (const rgraph::Node& n : p.document().nodes) if (n.kind == "flow.delay") hasDelay = true;
    CHECK(hasDelay);
}

// Manual end-to-end check of the level graph with the real game (skipped unless GRAPH_E2E_LEVEL=<GameData> is set): builds e2e's level graph the way
// a person does (door selected: "Open" on start, "On Opened" sets a variable) from the game's own API file and publishes it. The game then runs
// GameData/scripts/levels/e2e.g.rscript by itself; its trace file tells whether On Opened fired. The node guid to look for is written to
// <GameData>/scripts/levels/e2e.opened_node.
TEST_CASE("graph: end to end with the game - level graph") {
    const QByteArray game = qgetenv("GRAPH_E2E_LEVEL");
    if (game.isEmpty()) return;
    graph::GraphPanel p;
    p.gameRoot = [game] { return QString::fromUtf8(game); };
    p.levelName = [] { return QStringLiteral("e2e"); };
    QString err;
    REQUIRE(p.refreshApi());
    REQUIRE_MESSAGE(p.openLevelGraph(&err), err.toStdString());
    graph::EntityInfo door{QStringLiteral("e_902c5c0f"), QStringLiteral("func_door"), QStringLiteral("door01")};
    p.pickEntity = [&door](graph::EntityInfo& info) { info = door; return true; };
    const auto entries = p.entityEntries(door);
    const auto find = [&](const std::string& t) { for (const auto& e : entries) if (e.title == t) return e; return rgraph::PaletteEntry{}; };
    REQUIRE(!find("Open").kind.empty());
    REQUIRE(!find("On Opened").kind.empty());
    const QString open = p.placeEntry(find("Open"), QPointF(300, 0));
    REQUIRE(p.connectPins(startGuid(p), "Then", open, "In"));
    p.document().variables.push_back({"Opened", "int32", "0", false});
    const QString ev = p.placeEntry(find("On Opened"), QPointF(0, 300));
    const QString set = p.addNode("var.set", {{"var", "Opened"}});
    p.document().FindNode(set.toStdString())->props["Value"] = "1";
    REQUIRE(p.connectPins(ev, "Then", set, "In"));
    p.regenerateNow();
    REQUIRE_MESSAGE(p.generated().ok, p.sourceText().toStdString());
    REQUIRE_MESSAGE(p.saveFile(p.levelGraphPath(), &err), err.toStdString());
    REQUIRE_MESSAGE(p.publishScript(QString::fromUtf8(game), &err), err.toStdString());
    QFile f(QDir(QString::fromUtf8(game)).filePath("scripts/levels/e2e.opened_node"));
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(set.toUtf8());
    MESSAGE(p.sourceText().toStdString());
}

// Unreal's pin handling with real mouse events: a drag from a wired pin starts a NEW wire and leaves the old one alone until the new one lands; a
// replaced wire comes back with undo; Alt+click breaks a pin's wires.
TEST_CASE("graph: dragging from wired pins keeps the wire until a new one replaces it") {
    graph::GraphPanel p;
    p.resize(1100, 700);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    p.document().variables.push_back({"N", "int32", "0", false});
    const QString setN = p.addNode("var.set", {{"var", "N"}});
    const QString a = p.addNode("lit.int32", {});
    const QString b = p.addNode("lit.int32", {});
    REQUIRE(!setN.isEmpty());
    REQUIRE(!a.isEmpty());
    REQUIRE(!b.isEmpty());
    auto* view = p.findChild<QGraphicsView*>();
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    REQUIRE(rg);
    const auto id = [&](const QString& g) { return rg->idOf(g.toStdString()); };
    rg->setNodeData(id(startGuid(p)), QtNodes::NodeRole::Position, QPointF(-300, -150));
    rg->setNodeData(id(a), QtNodes::NodeRole::Position, QPointF(0, 0));
    rg->setNodeData(id(b), QtNodes::NodeRole::Position, QPointF(0, 160));
    rg->setNodeData(id(setN), QtNodes::NodeRole::Position, QPointF(320, 0));
    REQUIRE(p.connectPins(a, "Value", setN, "Value"));
    REQUIRE(p.connectPins(startGuid(p), "Then", setN, "In"));
    view->fitInView(QRectF(-360, -200, 900, 560), Qt::KeepAspectRatio);
    QCoreApplication::processEvents();
    const auto pinAt = [&](const QString& g, const char* pin, bool input) {
        const QtNodes::NodeId n = id(g);
        const auto pins = rg->pinsOf(n, input);
        for (size_t i = 0; i < pins.size(); ++i)
            if (pins[i].name == pin) {
                const QPointF pos = rg->nodeData(n, QtNodes::NodeRole::Position).toPointF();
                return view->mapFromScene(pos + scene->nodeGeometry().portPosition(n, input ? QtNodes::PortType::In : QtNodes::PortType::Out, static_cast<QtNodes::PortIndex>(i)));
            }
        return QPoint(-1, -1);
    };
    const auto drag = [&](QPoint from, QPoint to, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QTest::mouseMove(view->viewport(), from);
        QTest::mousePress(view->viewport(), Qt::LeftButton, mods, from);
        QCoreApplication::processEvents();
        for (int i = 1; i <= 8; ++i) { QTest::mouseMove(view->viewport(), from + (to - from) * i / 8); QCoreApplication::processEvents(); }
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, mods, to);
        QCoreApplication::processEvents();
    };
    const auto wired = [&](const QString& from, const char* fromPin, const QString& to, const char* toPin) {
        for (const rgraph::Wire& w : p.document().wires)
            if (w.fromNode == from.toStdString() && w.fromPin == fromPin && w.toNode == to.toStdString() && w.toPin == toPin) return true;
        return false;
    };
    const auto closePopups = [] {
        for (QWidget* w : QApplication::topLevelWidgets()) if (w->isVisible() && w->windowFlags().testFlag(Qt::Popup)) w->close();
        QCoreApplication::processEvents();
    };
    const QPoint valueIn = pinAt(setN, "Value", true);
    REQUIRE(valueIn.x() >= 0);
    // 1. from a wired input into empty space: the wire stays, and the search offers nodes that FEED the input
    drag(valueIn, view->mapFromScene(QPointF(320, 380)));
    CHECK(wired(a, "Value", setN, "Value"));
    bool popup = false;
    for (QWidget* w : QApplication::topLevelWidgets()) if (w->isVisible() && w->windowFlags().testFlag(Qt::Popup)) popup = true;
    CHECK(popup);
    closePopups();
    // 2. a click on a wired execution output does not delete its wire
    const QPoint thenOut = pinAt(startGuid(p), "Then", false);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, thenOut);
    QCoreApplication::processEvents();
    closePopups();
    CHECK(wired(startGuid(p), "Then", setN, "In"));
    // 3. from the wired input to another output: the new wire replaces the old one; undo brings the old one back
    drag(valueIn, pinAt(b, "Value", false));
    CHECK(wired(b, "Value", setN, "Value"));
    CHECK(!wired(a, "Value", setN, "Value"));
    p.undo();
    CHECK(wired(a, "Value", setN, "Value"));
    CHECK(!wired(b, "Value", setN, "Value"));
    // 4. Alt+click breaks the pin's wires, one undo step restores them
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::AltModifier, valueIn);
    QCoreApplication::processEvents();
    CHECK(!wired(a, "Value", setN, "Value"));
    p.undo();
    CHECK(wired(a, "Value", setN, "Value"));
    // 5. Ctrl+drag picks the existing wire up and moves it to another input... here: drops it on empty space, which removes it (Unreal does the same)
    drag(valueIn, view->mapFromScene(QPointF(320, 380)), Qt::ControlModifier);
    closePopups();
    CHECK(!wired(a, "Value", setN, "Value"));
}

// One pick, one undo step: an entity's function brings its reference and the wire; Ctrl+Z removes all of it.
TEST_CASE("graph: adding an entity's function is one undo step") {
    graph::GraphPanel p;
    QTemporaryDir dir;
    {
        QFile f(dir.filePath("api.json"));
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(R"({"functions":[{"name":"Door.Open","ret":"void","method":true,"category":"Door","params":[{"name":"self","type":"Door"}]}],"events":[]})");
    }
    QString err;
    REQUIRE(p.loadApiFile(dir.filePath("api.json"), &err));
    graph::EntityInfo gate{QStringLiteral("e_77"), QStringLiteral("func_door"), QStringLiteral("gate")};
    rgraph::PaletteEntry open;
    for (const auto& e : p.entityEntries(gate)) if (e.title == "Open") open = e;
    REQUIRE(!open.kind.empty());
    const size_t before = p.document().nodes.size();
    REQUIRE(!p.placeEntry(open, QPointF(300, 0)).isEmpty());
    CHECK(p.document().nodes.size() == before + 2);
    CHECK(p.document().wires.size() == 1);
    p.undo();
    CHECK(p.document().nodes.size() == before);
    CHECK(p.document().wires.empty());
    p.redo();
    CHECK(p.document().nodes.size() == before + 2);
    CHECK(p.document().wires.size() == 1);
}

// Editing a property (here a constant on the node) used to reset the scene and with it the whole undo history.
TEST_CASE("graph: editing a constant keeps the undo history") {
    graph::GraphPanel p;
    const size_t before = p.document().nodes.size();
    rgraph::PaletteEntry e;
    for (const auto& x : p.library().Palette(p.document())) if (x.kind == "flow.delay") e = x;
    REQUIRE(!e.kind.empty());
    p.addNodeUndoable(e);
    REQUIRE(p.document().nodes.size() == before + 1);
    p.setConstant(p.document().nodes.back().guid, "Seconds", "3.5");
    CHECK(p.document().nodes.back().Prop("Seconds") == "3.5");
    p.undo();   // the edit is a step of its own: the old value is back, the node stays
    CHECK(p.document().nodes.size() == before + 1);
    CHECK(p.document().nodes.back().Prop("Seconds") != "3.5");
    p.redo();
    CHECK(p.document().nodes.back().Prop("Seconds") == "3.5");
    p.undo();
    p.undo();   // and the history before the edit is still there
    CHECK(p.document().nodes.size() == before);
}

// P0-7: the API is found where the game writes it (its own GameData), and without any API the entity section says how to get one.
TEST_CASE("graph: the game's API is found in the game's own GameData") {
    QTemporaryDir assets, game;
    QDir(game.path()).mkpath("GameData");
    {
        QFile f(QDir(game.path()).filePath("GameData/script_api.json"));
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(R"({"functions":[{"name":"Door.Open","ret":"void","method":true,"category":"Door","params":[{"name":"self","type":"Door"}]}],"events":[{"class":"Door","name":"OnOpened","params":[]}]})");
    }
    graph::GraphPanel p;
    p.gameRoot = [&assets] { return assets.path(); };
    graph::EntityInfo gate{QStringLiteral("e_77"), QStringLiteral("func_door"), QStringLiteral("gate")};
    bool findOffered = false;
    for (const auto& e : p.entityEntries(gate)) if (e.kind == "__find_api") findOffered = true;
    CHECK(findOffered);   // no API: the entity's section offers to find it
    CHECK(p.apiFile().isEmpty());
    p.gameWorkingDir = [&game] { return game.path(); };
    CHECK(!p.apiFile().isEmpty());
    REQUIRE(p.refreshApi());
    bool hasEvent = false;
    findOffered = false;
    for (const auto& e : p.entityEntries(gate)) { if (e.kind == "event.entity") hasEvent = true; if (e.kind == "__find_api") findOffered = true; }
    CHECK(hasEvent);
    CHECK(!findOffered);
    // a file the user picked wins
    QString picked = QDir(game.path()).filePath("GameData/script_api.json");
    p.apiFileSetting = [&picked] { return picked; };
    CHECK(QFileInfo(p.apiFile()) == QFileInfo(picked));
}

// P0-4 and P0-6: a wire dropped on a pin's label or on a node's body connects; a node with several fitting pins is listed once per pin.
TEST_CASE("graph: wires land on labels and node bodies; the search lists each fitting pin") {
    graph::GraphPanel p;
    p.resize(1100, 700);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    p.document().variables.push_back({"N", "int32", "0", false});
    const QString setN = p.addNode("var.set", {{"var", "N"}});
    const QString a = p.addNode("lit.int32", {});
    const QString delay = p.addNode("flow.delay", {});
    auto* view = p.findChild<QGraphicsView*>();
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    REQUIRE(rg);
    const auto id = [&](const QString& g) { return rg->idOf(g.toStdString()); };
    const QString start = startGuid(p);
    rg->setNodeData(id(start), QtNodes::NodeRole::Position, QPointF(-300, 200));
    rg->setNodeData(id(a), QtNodes::NodeRole::Position, QPointF(0, 0));
    rg->setNodeData(id(setN), QtNodes::NodeRole::Position, QPointF(320, 0));
    rg->setNodeData(id(delay), QtNodes::NodeRole::Position, QPointF(100, 260));
    view->fitInView(QRectF(-360, -100, 900, 500), Qt::KeepAspectRatio);
    QCoreApplication::processEvents();
    const auto slotOf = [&](const QString& g, const char* pin, bool input) {
        const graph::NodeLayout L = graph::layoutNode(*rg, id(g));
        for (const graph::PinSlot& s : input ? L.in : L.out) if (s.name == QLatin1String(pin)) return s;
        return graph::PinSlot{};
    };
    const auto toView = [&](const QString& g, QPointF local) { return view->mapFromScene(rg->nodeData(id(g), QtNodes::NodeRole::Position).toPointF() + local); };
    const auto drag = [&](QPoint from, QPoint to) {
        QTest::mouseMove(view->viewport(), from);
        QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, from);
        QCoreApplication::processEvents();
        for (int i = 1; i <= 8; ++i) { QTest::mouseMove(view->viewport(), from + (to - from) * i / 8); QCoreApplication::processEvents(); }
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, to);
        QCoreApplication::processEvents();
        for (QWidget* w : QApplication::topLevelWidgets()) if (w->isVisible() && w->windowFlags().testFlag(Qt::Popup)) w->close();
    };
    const auto wired = [&](const QString& f, const char* fp, const QString& t, const char* tp) {
        for (const rgraph::Wire& w : p.document().wires) if (w.fromNode == f.toStdString() && w.fromPin == fp && w.toNode == t.toStdString() && w.toPin == tp) return true;
        return false;
    };
    // on the label "Value" of Set N (not on its circle)
    const graph::PinSlot val = slotOf(setN, "Value", true);
    REQUIRE(!val.name.isEmpty());
    const QPointF onLabel(val.labelPos.x() + 6, val.pos.y());
    drag(toView(a, slotOf(a, "Value", false).pos), toView(setN, onLabel));
    CHECK(wired(a, "Value", setN, "Value"));
    // on Delay's body: its first free input that takes an execution wire
    const QSize sz = scene->nodeGeometry().size(id(delay));
    drag(toView(start, slotOf(start, "Then", false).pos), toView(delay, QPointF(sz.width() / 2.0, sz.height() - 6)));
    CHECK(wired(start, "Then", delay, "In"));
    // the search after a drag off an execution output lists Gate once per input, and the pick wires that input
    const auto outs = rg->pinsOf(id(delay), false);
    size_t doneIdx = 0;
    for (size_t i = 0; i < outs.size(); ++i) if (outs[i].name == "Done") doneIdx = i;
    const auto fit = p.entriesFor(id(delay), QtNodes::PortType::Out, static_cast<QtNodes::PortIndex>(doneIdx));
    rgraph::PaletteEntry gateOpen;
    int gates = 0;
    for (const auto& e : fit) if (e.kind == "flow.gate") { ++gates; if (e.title == "Gate: Open") gateOpen = e; }
    CHECK(gates == 4);   // Enter, Open, Close, Toggle
    REQUIRE(!gateOpen.kind.empty());
    const QString g = p.addConnectedNode(gateOpen, id(delay), QtNodes::PortType::Out, static_cast<QtNodes::PortIndex>(doneIdx), QPointF(400, 260));
    REQUIRE(!g.isEmpty());
    CHECK(wired(delay, "Done", g, "Open"));
    CHECK(p.document().FindNode(g.toStdString())->title == "Gate");
    int binops = 0;
    for (const auto& e : p.entriesFor(id(a), QtNodes::PortType::Out, 0)) if (e.kind == "math.binop" && e.title.find(": ") != std::string::npos) ++binops;
    CHECK(binops == 0);   // symmetric math is listed once
}

// P1-1: right-click on a pin: break links (all or one), promote to variable, reset to default; each one undo step.
TEST_CASE("graph: the pin menu breaks links, promotes to a variable and resets") {
    graph::GraphPanel p;
    p.document().variables.push_back({"N", "int32", "0", false});
    const QString src = p.addNode("lit.int32", {});
    const QString s1 = p.addNode("var.set", {{"var", "N"}}, QPointF(0, 80));
    const QString s2 = p.addNode("var.set", {{"var", "N"}}, QPointF(0, 160));
    REQUIRE(p.connectPins(src, "Value", s1, "Value"));
    REQUIRE(p.connectPins(src, "Value", s2, "Value"));
    auto* model = dynamic_cast<graph::RGraphModel*>(&dynamic_cast<graph::GraphScene*>(p.findChild<QGraphicsView*>()->scene())->graphModel());
    REQUIRE(model);
    const auto find = [](QMenu* m, const QString& part) -> QAction* {
        for (QAction* a : m->actions()) if (a->text().contains(part)) return a;
        return nullptr;
    };
    // an output with two wires
    QMenu* m = p.pinMenu(model->idOf(src.toStdString()), QtNodes::PortType::Out, 0);
    REQUIRE(m);
    REQUIRE(find(m, "Break all 2 links"));
    CHECK(find(m, "Break link to"));
    CHECK(find(m, "Promote to variable"));
    find(m, "Break link to")->trigger();
    CHECK(p.document().wires.size() == 1);
    p.undo();
    CHECK(p.document().wires.size() == 2);
    delete m;
    m = p.pinMenu(model->idOf(src.toStdString()), QtNodes::PortType::Out, 0);
    find(m, "Break all 2 links")->trigger();
    CHECK(p.document().wires.empty());
    p.undo();   // one step for both wires
    CHECK(p.document().wires.size() == 2);
    delete m;
    // an input with a constant: reset and promote
    p.setConstant(s1.toStdString(), "Value", "5");
    const auto idS1 = model->idOf(s1.toStdString());
    const auto ins = model->pinsOf(idS1, true);
    QtNodes::PortIndex valueIdx = 0;
    for (size_t i = 0; i < ins.size(); ++i) if (ins[i].name == "Value") valueIdx = static_cast<QtNodes::PortIndex>(i);
    const size_t nodesBefore = p.document().nodes.size();
    m = p.pinMenu(idS1, QtNodes::PortType::In, valueIdx);
    REQUIRE(m);
    find(m, "Promote to variable")->trigger();
    REQUIRE(p.document().variables.size() == 2);
    CHECK(p.document().variables.back().defaultText == "5");
    CHECK(p.document().nodes.size() == nodesBefore + 1);
    CHECK(p.document().nodes.back().kind == "var.get");
    p.undo();
    CHECK(p.document().nodes.size() == nodesBefore);
    delete m;
    m = p.pinMenu(idS1, QtNodes::PortType::In, valueIdx);
    QAction* reset = find(m, "Reset to default");
    REQUIRE(reset);
    CHECK(reset->isEnabled());
    reset->trigger();
    CHECK(p.document().FindNode(s1.toStdString())->Prop("Value").empty());
    p.undo();   // reset is a step too
    CHECK(p.document().FindNode(s1.toStdString())->Prop("Value") == "5");
    delete m;
}

// P1-5: while a wire is dragged the scene knows it (pins that do not fit fade), and a refused pin says why.
TEST_CASE("graph: a dragged wire is known to the scene and a refused pin says why") {
    graph::GraphPanel p;
    p.resize(900, 600);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    const QString src = p.addNode("lit.int32", {});
    const QString delay = p.addNode("flow.delay", {}, QPointF(300, 0));
    auto* view = p.findChild<QGraphicsView*>();
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    auto* model = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    REQUIRE(model);
    const auto sid = model->idOf(src.toStdString());
    const auto did = model->idOf(delay.toStdString());
    // an integer cannot drive an execution pin: the reason is given in words
    const QString why = model->whyNot(QtNodes::ConnectionId{sid, 0, did, 0});
    CHECK(!why.isEmpty());
    CHECK(scene->dragHint);
    // a real press on the value pin starts a draft wire; releasing in empty space ends it
    const graph::NodeLayout L = graph::layoutNode(*model, sid);
    REQUIRE(!L.out.empty());
    const QPoint from = view->mapFromScene(model->nodeData(sid, QtNodes::NodeRole::Position).toPointF() + L.out[0].pos);
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, from);
    QTest::mouseMove(view->viewport(), from + QPoint(40, 60));
    QCoreApplication::processEvents();
    CHECK(scene->draftConnection() != nullptr);
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, from + QPoint(40, 60));
    QCoreApplication::processEvents();
    for (QWidget* w : QApplication::topLevelWidgets()) if (w->isVisible() && w->windowFlags().testFlag(Qt::Popup)) w->close();
    CHECK(scene->draftConnection() == nullptr);
}

// P1-3: an entity dragged from the Outliner onto the canvas becomes (or finds) its reference node.
TEST_CASE("graph: an entity dropped from the outliner becomes its reference") {
    graph::GraphPanel p;
    p.resize(900, 600);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    p.findEntity = [](const QString& id, graph::EntityInfo& info) {
        if (id != QLatin1String("e_55")) return false;
        info = graph::EntityInfo{id, QStringLiteral("func_door"), QStringLiteral("cellDoor")};
        return true;
    };
    CHECK(p.dropEntity(QStringLiteral("nope"), QPointF(0, 0), false).isEmpty());
    const size_t before = p.document().nodes.size();
    const QString g = p.dropEntity(QStringLiteral("e_55"), QPointF(100, 100), false);
    REQUIRE(!g.isEmpty());
    CHECK(p.document().nodes.size() == before + 1);
    const rgraph::Node* n = p.document().FindNode(g.toStdString());
    REQUIRE(n);
    CHECK(n->kind == "entity.ref");
    CHECK(n->Prop("id") == "e_55");
    CHECK(n->title == "cellDoor");
    // the same entity again: the existing reference
    CHECK(p.dropEntity(QStringLiteral("e_55"), QPointF(300, 300), false) == g);
    CHECK(p.document().nodes.size() == before + 1);
    // the drop event itself, as the outliner sends it
    auto* view = p.findChild<QGraphicsView*>();
    auto* data = new QMimeData();
    data->setData(QStringLiteral("application/x-mapeditor-entity"), QByteArray("e_55"));
    QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(view->viewport(), &enter);
    CHECK(enter.isAccepted());
    delete data;
}

// P1-4: the variables list in the left column: add, rename in place (the nodes follow), drag onto the canvas for a Get or Set.
TEST_CASE("graph: the variables list adds, renames and drops Get and Set nodes") {
    graph::GraphPanel p;
    p.resize(1000, 600);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    QListWidget* list = p.variableList();
    REQUIRE(list);
    CHECK(list->count() == 0);
    p.document().variables.push_back({"Health", "int32", "100", false});
    p.refreshVariables();
    REQUIRE(list->count() == 1);
    CHECK(list->item(0)->text() == "Health");
    // drop with Ctrl: a Get; with Alt: a Set
    const QString get = p.dropVariable(QStringLiteral("Health"), QPointF(0, 0), Qt::ControlModifier, QPoint(), false);
    const QString set = p.dropVariable(QStringLiteral("Health"), QPointF(0, 100), Qt::AltModifier, QPoint(), false);
    REQUIRE(!get.isEmpty());
    REQUIRE(!set.isEmpty());
    CHECK(p.document().FindNode(get.toStdString())->kind == "var.get");
    CHECK(p.document().FindNode(set.toStdString())->kind == "var.set");
    CHECK(p.dropVariable(QStringLiteral("Nope"), QPointF(0, 0), Qt::ControlModifier, QPoint(), false).isEmpty());
    // rename in place: the nodes follow
    list->item(0)->setText(QStringLiteral("Hit Points"));   // not an identifier: refused
    CHECK(p.document().variables[0].symbol == "Health");
    list->item(0)->setText(QStringLiteral("Hitpoints"));
    CHECK(p.document().variables[0].symbol == "Hitpoints");
    CHECK(p.document().FindNode(get.toStdString())->Prop("var") == "Hitpoints");
    CHECK(list->item(0)->text() == "Hitpoints");
    // the drag carries the name
    list->setCurrentRow(0);
    QMimeData* m = list->model()->mimeData({list->model()->index(0, 0)});
    REQUIRE(m);
    CHECK(m->data(QStringLiteral("application/x-mapeditor-graph-variable")) == "Hitpoints");
    delete m;
}

// P1-7: a node dragged out of the side list lands where it is dropped.
TEST_CASE("graph: a node dragged from the side list is placed at the drop point") {
    graph::GraphPanel p;
    p.resize(1000, 600);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    auto* pal = p.findChild<graph::PaletteWidget*>();
    REQUIRE(pal);
    int idx = -1;
    for (int i = 0; pal->entryAt(i); ++i) if (pal->entryAt(i)->kind == "flow.delay") idx = i;
    REQUIRE(idx >= 0);
    const size_t before = p.document().nodes.size();
    const QString g = p.dropPaletteEntry(idx, QPointF(420, 260));
    REQUIRE(!g.isEmpty());
    CHECK(p.document().nodes.size() == before + 1);
    const rgraph::Node* n = p.document().FindNode(g.toStdString());
    REQUIRE(n);
    CHECK(n->kind == "flow.delay");
    {   // DX.14: the drop point snaps to the grid (the node lands on the nearest grid point of its anchor pin)
        auto* sc = dynamic_cast<graph::GraphScene*>(p.findChild<QGraphicsView*>()->scene());
        auto* rg = dynamic_cast<graph::RGraphModel*>(&sc->graphModel());
        const QPointF want = graph::snapTopLeft(graph::layoutNode(*rg, rg->idOf(g.toStdString())), QPointF(420, 260));
        CHECK(std::abs(n->x - want.x()) < 1.0);
        CHECK(std::abs(n->y - want.y()) < 1.0);
    }
    p.undo();
    CHECK(p.document().nodes.size() == before);
    CHECK(p.dropPaletteEntry(100000, QPointF()).isEmpty());
}

// P1-6: a number dropped on a pin of another numeric type connects (the cast is written when the script is generated).
TEST_CASE("graph: an int wire goes into a float pin") {
    graph::GraphPanel p;
    p.document().variables.push_back({"Speed", "float", "0.0", false});
    const QString src = p.addNode("lit.int32", {});
    const QString set = p.addNode("var.set", {{"var", "Speed"}}, QPointF(300, 0));
    REQUIRE(p.connectPins(startGuid(p), "Then", set, "In"));
    CHECK(p.connectPins(src, "Value", set, "Value"));
    CHECK(p.document().wires.size() == 2);
    p.regenerateNow();
    CHECK(p.sourceText().contains("float("));
    // and the search after dragging an int offers float nodes
    const QString str = p.addNode("lit.string", {}, QPointF(0, 200));
    const QString br = p.addNode("flow.branch", {}, QPointF(300, 200));
    CHECK(!p.connectPins(str, "Value", br, "Condition"));
}

// P1-9: the toolbar's chip says what the compiler thinks, in a word.
TEST_CASE("graph: the compile chip says Compiled, warnings or errors") {
    graph::GraphPanel p;
    p.regenerateNow();
    const QString clean = p.statusChipText();
    CHECK((clean == "Compiled" || clean.contains("warning")));
    // a node nothing leads to: a warning
    p.addNode("flow.delay", {});
    p.regenerateNow();
    CHECK(p.statusChipText().contains("warning"));
    // a reference that points at no entity: an error
    REQUIRE(!p.addNode("entity.ref", {}, QPointF(200, 0)).isEmpty());
    p.regenerateNow();
    CHECK(p.statusChipText().contains("error"));
}

// P1-8: Sequence, Switch and Parallel get and lose pins from their right-click menu, each one undo step.
TEST_CASE("graph: a sequence node gets and loses pins from its menu") {
    graph::GraphPanel p;
    const QString seq = p.addNode("flow.sequence", {});
    REQUIRE(!seq.isEmpty());
    auto* scene = dynamic_cast<graph::GraphScene*>(p.findChild<QGraphicsView*>()->scene());
    auto* model = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    const auto id = model->idOf(seq.toStdString());
    const auto outs = [&] { return model->pinsOf(id, false).size(); };
    const size_t before = outs();
    QMenu menu;
    REQUIRE(scene->extendNodeMenu);
    scene->extendNodeMenu(&menu, id);
    QAction* add = nullptr;
    for (QAction* a : menu.actions()) if (a->text() == "Add pin") add = a;
    REQUIRE(add);
    add->trigger();
    CHECK(outs() == before + 1);
    p.undo();
    CHECK(outs() == before);
    p.redo();
    CHECK(outs() == before + 1);
    QMenu menu2;
    scene->extendNodeMenu(&menu2, id);
    for (QAction* a : menu2.actions()) if (a->text() == "Remove last pin") a->trigger();
    CHECK(outs() == before);
}

// P1-10: variable edits are undo steps (add, rename with its nodes, type).
TEST_CASE("graph: variable edits can be undone") {
    graph::GraphPanel p;
    p.addVariable();
    REQUIRE(p.document().variables.size() == 1);
    const std::string name = p.document().variables[0].symbol;
    const QString get = p.dropVariable(QString::fromStdString(name), QPointF(0, 0), Qt::ControlModifier, QPoint(), false);
    REQUIRE(!get.isEmpty());
    p.variableList()->item(0)->setText(QStringLiteral("Ammo"));
    CHECK(p.document().variables[0].symbol == "Ammo");
    CHECK(p.document().FindNode(get.toStdString())->Prop("var") == "Ammo");
    p.undo();   // the rename, nodes included
    CHECK(p.document().variables[0].symbol == name);
    CHECK(p.document().FindNode(get.toStdString())->Prop("var") == name);
    p.redo();
    CHECK(p.document().variables[0].symbol == "Ammo");
    p.undo();
    p.undo();   // the Get node
    p.undo();   // the variable
    CHECK(p.document().variables.empty());
    CHECK(p.variableList()->count() == 0);
}

// P2-1, P2-3, P2-4: B / D / S + click, C for a comment around the selection, Home and F.
TEST_CASE("graph: canvas keys place nodes, comment the selection and frame") {
    graph::GraphPanel p;
    p.resize(900, 600);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    auto* view = p.findChild<QGraphicsView*>();
    const size_t before = p.document().nodes.size();
    QTest::keyPress(view, Qt::Key_D);
    const QPoint at = view->viewport()->rect().center() + QPoint(150, 80);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, at);
    QTest::keyRelease(view, Qt::Key_D);
    REQUIRE(p.document().nodes.size() == before + 1);
    CHECK(p.document().nodes.back().kind == "flow.delay");
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, at + QPoint(0, 200));   // the key is up: a plain click places nothing
    CHECK(p.document().nodes.size() == before + 1);
    // a comment around the selected nodes
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    for (QGraphicsItem* it : scene->items()) it->setSelected(false);
    int n = 0;
    for (QGraphicsItem* it : scene->items()) if (qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it)) { it->setSelected(true); ++n; }
    REQUIRE(n >= 2);
    const QString c = p.commentSelection();
    REQUIRE(!c.isEmpty());
    const rgraph::Node* cn = p.document().FindNode(c.toStdString());
    CHECK(cn->kind == "util.comment");
    CHECK(std::atoi(cn->Prop("w").c_str()) > 100);
    p.frameAll();
    p.frameSelection();
}

// P2-7: a method call whose target is a reference to a named entity says which one.
TEST_CASE("graph: a call's subtitle names the entity wired into its target") {
    QTemporaryDir game;
    QDir(game.path()).mkpath("GameData");
    {
        QFile f(QDir(game.path()).filePath("GameData/script_api.json"));
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(R"({"functions":[{"name":"Door.Open","ret":"void","method":true,"category":"Door","params":[{"name":"self","type":"Door"}]}],"events":[]})");
    }
    graph::GraphPanel p;
    p.gameWorkingDir = [&game] { return game.path(); };
    p.gameRoot = [&game] { return game.path() + "/none"; };
    REQUIRE(p.refreshApi());
    graph::EntityInfo door{QStringLiteral("e_9"), QStringLiteral("func_door"), QStringLiteral("cellDoor")};
    p.findEntity = [door](const QString&, graph::EntityInfo& info) { info = door; return true; };
    rgraph::PaletteEntry open;
    for (const auto& e : p.entityEntries(door)) if (e.kind == "call") open = e;
    REQUIRE(!open.kind.empty());
    const QString call = p.placeEntry(open, QPointF(300, 0));
    REQUIRE(!call.isEmpty());
    auto* model = dynamic_cast<graph::RGraphModel*>(&dynamic_cast<graph::GraphScene*>(p.findChild<QGraphicsView*>()->scene())->graphModel());
    CHECK(graph::layoutNode(*model, model->idOf(call.toStdString())).subtitle == "Target is cellDoor");
}

// P2-9: a pin has a tooltip with its name and type.
TEST_CASE("graph: a pin's tooltip names it and gives its type") {
    graph::GraphPanel p;
    const QString lit = p.addNode("lit.int32", {});
    auto* scene = dynamic_cast<graph::GraphScene*>(p.findChild<QGraphicsView*>()->scene());
    auto* model = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    REQUIRE(scene->pinTip);
    const QString tip = scene->pinTip(model->idOf(lit.toStdString()), QtNodes::PortType::Out, 0);
    CHECK(tip.contains("Value"));
    CHECK(tip.contains("int32"));
    const QString start = startGuid(p);
    CHECK(scene->pinTip(model->idOf(start.toStdString()), QtNodes::PortType::Out, 0).contains("execution"));
}

// P2-2: a double click on a wire puts a reroute node on it.
TEST_CASE("graph: a reroute splits a wire and undo joins it again") {
    graph::GraphPanel p;
    p.document().variables.push_back({"N", "int32", "0", false});
    const QString src = p.addNode("lit.int32", {});
    const QString set = p.addNode("var.set", {{"var", "N"}}, QPointF(400, 0));
    REQUIRE(p.connectPins(src, "Value", set, "Value"));
    auto* scene = dynamic_cast<graph::GraphScene*>(p.findChild<QGraphicsView*>()->scene());
    auto* model = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    const QtNodes::ConnectionId wire{model->idOf(src.toStdString()), 0, model->idOf(set.toStdString()), 1};
    const size_t wires = p.document().wires.size();
    const QString k = p.insertReroute(wire, QPointF(200, 50));
    REQUIRE(!k.isEmpty());
    CHECK(p.document().FindNode(k.toStdString())->kind == "util.reroute");
    CHECK(p.document().wires.size() == wires + 1);
    p.undo();
    CHECK(p.document().wires.size() == wires);
    CHECK(p.document().FindNode(k.toStdString()) == nullptr);
}

// P2-8: the node search remembers what was placed last.
TEST_CASE("graph: the palette keeps recent picks first") {
    graph::GraphPanel p;
    CHECK(p.recentTitles().empty());
    rgraph::PaletteEntry delay, branch;
    for (const auto& e : p.library().Palette(p.document())) { if (e.kind == "flow.delay") delay = e; if (e.kind == "flow.branch") branch = e; }
    REQUIRE(!delay.kind.empty());
    REQUIRE(!branch.kind.empty());
    p.placeEntry(delay, QPointF(0, 0));
    p.placeEntry(branch, QPointF(0, 100));
    p.placeEntry(delay, QPointF(0, 200));
    const auto r = p.recentTitles();
    REQUIRE(r.size() == 2);
    CHECK(r[0] == delay.title);
    CHECK(r[1] == branch.title);
    bool listed = false;
    QString open;
    for (const auto& e : p.fullPalette(&open)) if (e.category == "Recent") listed = true;
    CHECK(listed);
    CHECK(open == "Recent");
}

// P2-5: Align lines selected nodes up on one edge; undo puts them back.
TEST_CASE("graph: align moves the selected nodes onto one edge") {
    graph::GraphPanel p;
    const QString a = p.addNode("flow.delay", {}, QPointF(0, 0));
    const QString b = p.addNode("flow.delay", {}, QPointF(130, 90));
    auto* scene = dynamic_cast<graph::GraphScene*>(p.findChild<QGraphicsView*>()->scene());
    auto* model = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    const auto pos = [&](const QString& g) { return model->nodeData(model->idOf(g.toStdString()), QtNodes::NodeRole::Position).toPointF(); };
    const QPointF pa = pos(a), pb = pos(b);
    for (QGraphicsItem* it : scene->items()) it->setSelected(false);
    for (QGraphicsItem* it : scene->items()) if (auto* n = qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it)) if (n->nodeId() == model->idOf(a.toStdString()) || n->nodeId() == model->idOf(b.toStdString())) n->setSelected(true);
    p.alignSelection(graph::GraphPanel::Edge::Left);
    CHECK(std::abs(pos(a).x() - pos(b).x()) < 1.0);
    p.undo();
    CHECK(std::abs(pos(a).x() - pa.x()) < 1.0);
    CHECK(std::abs(pos(b).x() - pb.x()) < 1.0);
}

// P1-9: the messages sit in a strip under the canvas that shows only while there is something to say.
TEST_CASE("graph: the messages strip appears with the first message") {
    graph::GraphPanel p;
    p.show();
    p.regenerateNow();
    auto* strip = p.findChild<QListWidget*>();   // the first list in the panel is the variables list; look for the messages one by its content
    QListWidget* msgs = nullptr;
    for (QListWidget* l : p.findChildren<QListWidget*>()) if (l != p.variableList()) msgs = l;
    REQUIRE(msgs);
    Q_UNUSED(strip);
    const bool hadMessages = msgs->count() > 0;
    CHECK(msgs->isVisibleTo(&p) == hadMessages);
    REQUIRE(!p.addNode("entity.ref", {}, QPointF(200, 0)).isEmpty());   // points at no entity: an error
    p.regenerateNow();
    CHECK(msgs->count() > 0);
    CHECK(msgs->isVisibleTo(&p));
}

// P1-3: "Add to Graph" on the selected entity (from the viewport's or the Outliner's menu) puts its reference in the view.
TEST_CASE("graph: add to graph puts the selected entity's reference in the view") {
    graph::GraphPanel p;
    p.resize(900, 600);
    p.show();
    CHECK(p.referenceSelected().isEmpty());   // nothing selected
    const graph::EntityInfo door{QStringLiteral("e_4"), QStringLiteral("func_door"), QStringLiteral("gate")};
    p.pickEntity = [door](graph::EntityInfo& info) { info = door; return true; };
    p.findEntity = [door](const QString&, graph::EntityInfo& info) { info = door; return true; };
    // the menu it opens is a popup: close it as soon as it shows
    QTimer::singleShot(0, [] { for (QWidget* w : QApplication::topLevelWidgets()) if (w->windowFlags().testFlag(Qt::Popup)) w->close(); });
    const QString g = p.referenceSelected();
    for (QWidget* w : QApplication::topLevelWidgets()) if (w->isVisible() && w->windowFlags().testFlag(Qt::Popup)) w->close();
    REQUIRE(!g.isEmpty());
    CHECK(p.document().FindNode(g.toStdString())->Prop("id") == "e_4");
}

// P3: references follow the level: a renamed entity renames its node, a deleted one is reported.
TEST_CASE("graph: references follow renamed and deleted entities") {
    graph::GraphPanel p;
    QString name = QStringLiteral("gate");
    bool exists = true;
    p.findEntity = [&](const QString& id, graph::EntityInfo& info) {
        if (!exists) return false;
        info = graph::EntityInfo{id, QStringLiteral("func_door"), name};
        return true;
    };
    const QString g = p.dropEntity(QStringLiteral("e_3"), QPointF(0, 0), false);
    REQUIRE(!g.isEmpty());
    CHECK(p.document().FindNode(g.toStdString())->title == "gate");
    name = QStringLiteral("cellDoor");
    p.syncEntities();
    CHECK(p.document().FindNode(g.toStdString())->title == "cellDoor");
    CHECK(p.document().FindNode(g.toStdString())->Prop("name") == "cellDoor");
    exists = false;
    p.syncEntities();
    CHECK(p.statusChipText().contains("error"));
    exists = true;
    p.syncEntities();
    CHECK(!p.statusChipText().contains("error"));
}

// P1-8: Sequence and Switch carry a "+ Add pin" row; a click on it adds a pin (one undo step).
TEST_CASE("graph: the add-pin row on a sequence node adds a pin") {
    graph::GraphPanel p;
    p.resize(900, 600);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    const QString seq = p.addNode("flow.sequence", {});
    auto* view = p.findChild<QGraphicsView*>();
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    auto* model = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    const auto id = model->idOf(seq.toStdString());
    graph::NodeLayout L = graph::layoutNode(*model, id);
    REQUIRE(!L.addRow.isNull());
    CHECK(L.addRow.bottom() <= L.size.height());
    const size_t before = model->pinsOf(id, false).size();
    const QPoint click = view->mapFromScene(model->nodeData(id, QtNodes::NodeRole::Position).toPointF() + L.addRow.center());
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, click);
    CHECK(model->pinsOf(id, false).size() == before + 1);
    p.undo();
    CHECK(model->pinsOf(id, false).size() == before);
    // other nodes have no such row
    const QString d = p.addNode("flow.delay", {}, QPointF(300, 0));
    CHECK(graph::layoutNode(*model, model->idOf(d.toStdString())).addRow.isNull());
}

// P1-8: a Custom Event gets and loses parameters on the node; its Call nodes follow.
TEST_CASE("graph: a custom event gets parameters from its add row") {
    graph::GraphPanel p;
    const QString ev = p.addNode("event.custom", {});
    REQUIRE(!ev.isEmpty());
    auto* scene = dynamic_cast<graph::GraphScene*>(p.findChild<QGraphicsView*>()->scene());
    auto* model = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    const auto id = model->idOf(ev.toStdString());
    CHECK(!graph::layoutNode(*model, id).addRow.isNull());
    const size_t before = model->pinsOf(id, false).size();
    p.addEventParameter(ev.toStdString());
    p.addEventParameter(ev.toStdString());
    CHECK(model->pinsOf(id, false).size() == before + 2);
    p.removeEventParameter(ev.toStdString());
    CHECK(model->pinsOf(id, false).size() == before + 1);
    p.undo();
    CHECK(model->pinsOf(id, false).size() == before + 2);
}

// Opt-in (GRAPH_SHOT=<png path>): renders a sample graph offscreen and saves it, to look at the real layout without a visible window.
TEST_CASE("graph: screenshot of a sample graph (opt-in)") {
    const QByteArray path = qgetenv("GRAPH_SHOT");
    if (path.isEmpty()) return;
    QTemporaryDir game;
    QDir(game.path()).mkpath("GameData");
    {
        QFile f(QDir(game.path()).filePath("GameData/script_api.json"));
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(R"({"functions":[{"name":"Door.Open","ret":"void","method":true,"category":"Door","params":[{"name":"self","type":"Door"}]}],"events":[{"class":"Door","name":"OnOpened","params":[]}]})");
    }
    graph::GraphPanel p;
    p.gameWorkingDir = [&game] { return game.path(); };
    p.gameRoot = [&game] { return game.path() + "/none"; };
    p.refreshApi();
    graph::EntityInfo door{QStringLiteral("e_9"), QStringLiteral("func_door"), QStringLiteral("cellDoor")};
    p.findEntity = [door](const QString&, graph::EntityInfo& info) { info = door; return true; };
    p.pickEntity = [door](graph::EntityInfo& info) { info = door; return true; };
    p.resize(1400, 800);
    p.show();
    (void)QTest::qWaitForWindowExposed(&p);
    p.addVariable();
    rgraph::PaletteEntry ev, open;
    for (const auto& e : p.entityEntries(door)) { if (e.kind == "event.entity") ev = e; if (e.kind == "call") open = e; }
    const QString a = p.placeEntry(ev, QPointF(0, 0));
    const QString b = p.placeEntry(open, QPointF(420, 0));
    p.connectPins(a, "Then", b, "In");
    p.addNode("flow.sequence", {}, QPointF(0, 200));
    p.addNode("event.custom", {}, QPointF(80, 120));
    p.addNode("lit.int32", {}, QPointF(-80, 160));
    p.regenerateNow();
    QCoreApplication::processEvents();
    p.grab().save(QString::fromLocal8Bit(path));
}

// P3: Ctrl+S on the canvas saves the graph and asks the host to save the map.
TEST_CASE("graph: ctrl+s saves the graph and the map together") {
    QTemporaryDir dir;
    const QString file = dir.filePath("g.rgraph.json");
    graph::GraphPanel p;
    p.resize(800, 500);
    p.show();
    (void)QTest::qWaitForWindowExposed(&p);
    QString err;
    REQUIRE(p.saveFile(file, &err));
    REQUIRE(p.openFile(file, &err));
    int mapSaves = 0;
    p.saveMap = [&mapSaves] { ++mapSaves; };
    p.addNode("flow.delay", {});
    auto* view = p.findChild<QGraphicsView*>();
    view->setFocus();
    QTest::keyClick(view, Qt::Key_S, Qt::ControlModifier);
    CHECK(mapSaves == 1);
    QFile f(file);
    REQUIRE(f.open(QIODevice::ReadOnly));
    CHECK(f.readAll().contains("flow.delay"));
}

// Navigation: dragging with the right or middle button pans the canvas; a right click that does not move still opens the menu.
TEST_CASE("graph: right and middle drag pan the canvas") {
    graph::GraphPanel p;
    p.resize(1000, 700);
    p.show();
    (void)QTest::qWaitForWindowExposed(&p);
    p.addNode("event.start", {});
    QCoreApplication::processEvents();
    auto* view = p.findChild<QGraphicsView*>();
    REQUIRE(view);
    for (const Qt::MouseButton b : {Qt::RightButton, Qt::MiddleButton}) {
        const QPoint centre = view->viewport()->rect().center();
        const QPointF before = view->mapToScene(centre);
        QTest::mouseMove(view->viewport(), centre);
        QTest::mousePress(view->viewport(), b, Qt::NoModifier, centre);
        QCoreApplication::processEvents();
        for (int i = 1; i <= 6; ++i) { QTest::mouseMove(view->viewport(), centre + QPoint(-20 * i, -10 * i)); QCoreApplication::processEvents(); }
        QTest::mouseRelease(view->viewport(), b, Qt::NoModifier, centre + QPoint(-120, -60));
        QCoreApplication::processEvents();
        const QPointF after = view->mapToScene(centre);
        INFO("button ", int(b), " before ", before.x(), ",", before.y(), " after ", after.x(), ",", after.y());
        CHECK(std::abs(after.x() - before.x()) > 20.0);   // the view moved with the drag (the content follows the mouse)
        CHECK(std::abs(after.y() - before.y()) > 10.0);
    }
}

// A cast is one node ("Cast To Door"), not also an "As<Door>" under the selected entity.
TEST_CASE("graph: casts are not listed twice for a selected entity") {
    graph::GraphPanel p;
    std::string err;
    REQUIRE(p.library().LoadFunctionsJson(R"({"functions":[{"name":"Entity.As<Door>","ret":"Entity<Door>","method":true,"pure":true,"category":"Cast","title":"Cast To Door","params":[{"name":"self","type":"Entity"}]},
        {"name":"Entity.GetName","ret":"string","method":true,"pure":true,"category":"Entity","params":[{"name":"self","type":"Entity"}]}],"events":[]})", &err));
    graph::EntityInfo gate{QStringLiteral("e_77"), QStringLiteral("func_door"), QStringLiteral("gate")};
    bool hasName = false, hasCast = false;
    for (const auto& e : p.entityEntries(gate)) {
        if (e.title == "Get Name") hasName = true;
        if (e.keywords.find("As<Door>") != std::string::npos) hasCast = true;
    }
    CHECK(hasName);
    CHECK(!hasCast);
}

// ---- DX.14: snapping keeps the wires straight ------------------------------------------------------------------------------------------

namespace {

// The scene y of the first Exec pin of a node in the given direction (0 when it has none).
double execPinSceneY(graph::RGraphModel& model, QtNodes::NodeId id, bool input) {
    const graph::NodeLayout L = graph::layoutNode(model, id);
    const auto& v = input ? L.in : L.out;
    for (const auto& s : v) if (s.exec) return model.nodeData(id, QtNodes::NodeRole::Position).toPointF().y() + s.pos.y();
    return 0.0;
}

bool onGrid(double v) { return std::abs(v / 13.0 - std::round(v / 13.0)) < 1e-6; }

} // namespace

TEST_CASE("graph snap: snapTopLeft puts the exec pins of different header heights on one grid line") {
    graph::GraphPanel p;
    p.resize(1100, 700);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    const QString start = p.addNode("event.start");
    const QString custom = p.addNode("event.custom", {{"params", "value:int32"}});
    REQUIRE(!start.isEmpty());
    REQUIRE(!custom.isEmpty());
    auto* view = p.findChild<QGraphicsView*>();
    REQUIRE(view);
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    REQUIRE(scene);
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    REQUIRE(rg);
    const QtNodes::NodeId startId = rg->idOf(start.toStdString());
    const QtNodes::NodeId customId = rg->idOf(custom.toStdString());
    const graph::NodeLayout ls = graph::layoutNode(*rg, startId);
    const graph::NodeLayout lc = graph::layoutNode(*rg, customId);
    REQUIRE(ls.headerH != lc.headerH);   // a one-line header and a subtitle header
    // snapped from nearby heights (the two anchors sit 14 apart, so these heights put both on the same grid line):
    // the exec pins end at exactly the same scene y, a multiple of the grid
    const QPointF ts = graph::snapTopLeft(ls, QPointF(100, 100));
    const QPointF tc = graph::snapTopLeft(lc, QPointF(100, 90));
    CHECK(onGrid(ts.x()));
    CHECK(onGrid(tc.x()));
    const double ys = ts.y() + graph::anchorOffset(ls).y();
    const double yc = tc.y() + graph::anchorOffset(lc).y();
    CHECK(ys == yc);
    CHECK(onGrid(ys));
    // a Note keeps its corner on the grid
    const QString note = p.addNode("util.comment");
    REQUIRE(!note.isEmpty());
    const graph::NodeLayout ln = graph::layoutNode(*rg, rg->idOf(note.toStdString()));
    REQUIRE(ln.shape == graph::NodeLayout::Shape::Note);
    const QPointF tn = graph::snapTopLeft(ln, QPointF(100, 100));
    CHECK(onGrid(tn.x()));
    CHECK(onGrid(tn.y()));
}

TEST_CASE("graph snap: dragging a node snaps its exec pin to the grid; Alt keeps the exact position") {
    graph::GraphPanel p;
    p.resize(1100, 700);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    p.addNode("event.start");
    const QString branch = p.addNode("flow.branch", {}, QPointF(220, 0));
    REQUIRE(!branch.isEmpty());
    auto* view = p.findChild<QGraphicsView*>();
    REQUIRE(view);
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    REQUIRE(scene);
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    REQUIRE(rg);
    const QtNodes::NodeId branchId = rg->idOf(branch.toStdString());
    view->fitInView(scene->itemsBoundingRect().adjusted(-60, -60, 60, 60), Qt::KeepAspectRatio);
    QCoreApplication::processEvents();
    const auto nodePos = [&](QtNodes::NodeId id) { return rg->nodeData(id, QtNodes::NodeRole::Position).toPointF(); };
    const auto pressPoint = [&](QtNodes::NodeId id) {   // on the title, clear of the pins
        const QPointF pos = nodePos(id);
        return view->mapFromScene(pos + QPointF(scene->nodeGeometry().size(id).width() / 2.0, 10.0));
    };
    // a plain drag: the exec pin ends on the grid
    const QPoint from = pressPoint(branchId);
    QTest::mouseMove(view->viewport(), from);
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, from);
    for (int i = 1; i <= 6; ++i) { QTest::mouseMove(view->viewport(), from + QPoint(7 * i, 5 * i)); QCoreApplication::processEvents(); }
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, from + QPoint(42, 30));
    QCoreApplication::processEvents();
    CHECK(onGrid(execPinSceneY(*rg, branchId, true)));
    // the same drag with Alt: the node keeps the exact unsnapped position
    const QPointF before = nodePos(branchId);
    const QPoint from2 = pressPoint(branchId);
    const QPoint to2 = from2 + QPoint(37, 23);
    QTest::mouseMove(view->viewport(), from2);
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, from2);
    QCoreApplication::processEvents();
    for (int i = 1; i <= 6; ++i) {   // QTest::mouseMove carries no modifiers: send the Alt moves by hand
        const QPoint at = from2 + QPoint(37 * i / 6, 23 * i / 6);
        QMouseEvent me(QEvent::MouseMove, at, view->viewport()->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, Qt::AltModifier);
        QApplication::sendEvent(view->viewport(), &me);
        QCoreApplication::processEvents();
    }
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::AltModifier, to2);
    QCoreApplication::processEvents();
    const QPointF expected = before + (view->mapToScene(to2) - view->mapToScene(from2));
    const QPointF after = nodePos(branchId);
    CHECK(std::abs(after.x() - expected.x()) < 1e-6);
    CHECK(std::abs(after.y() - expected.y()) < 1e-6);
}

TEST_CASE("graph snap: dragging two selected nodes keeps their relative offset") {
    graph::GraphPanel p;
    p.resize(1100, 700);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    const QString a = p.addNode("event.start");
    const QString b = p.addNode("flow.branch", {}, QPointF(220, 0));
    REQUIRE(!a.isEmpty());
    REQUIRE(!b.isEmpty());
    auto* view = p.findChild<QGraphicsView*>();
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    const QtNodes::NodeId aId = rg->idOf(a.toStdString());
    const QtNodes::NodeId bId = rg->idOf(b.toStdString());
    view->fitInView(scene->itemsBoundingRect().adjusted(-60, -60, 60, 60), Qt::KeepAspectRatio);
    QCoreApplication::processEvents();
    const auto nodePos = [&](QtNodes::NodeId id) { return rg->nodeData(id, QtNodes::NodeRole::Position).toPointF(); };
    const auto pressPoint = [&](QtNodes::NodeId id) {
        const QPointF pos = nodePos(id);
        return view->mapFromScene(pos + QPointF(scene->nodeGeometry().size(id).width() / 2.0, 10.0));
    };
    // select both: click the first, Ctrl-click the second
    const QPoint pa = pressPoint(aId), pb = pressPoint(bId);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, pa);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ControlModifier, pb);
    QCoreApplication::processEvents();
    CHECK(scene->selectedItems().size() == 2);
    const QPointF offsetBefore = nodePos(bId) - nodePos(aId);
    // drag the first one: both move by the same diff
    const QPoint to = pa + QPoint(39, 27);
    QTest::mouseMove(view->viewport(), pa);
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, pa);
    for (int i = 1; i <= 5; ++i) { QTest::mouseMove(view->viewport(), pa + QPoint(39 * i / 5, 27 * i / 5)); QCoreApplication::processEvents(); }
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, to);
    QCoreApplication::processEvents();
    const QPointF offsetAfter = nodePos(bId) - nodePos(aId);
    CHECK(std::abs(offsetAfter.x() - offsetBefore.x()) < 1e-6);
    CHECK(std::abs(offsetAfter.y() - offsetBefore.y()) < 1e-6);
}

TEST_CASE("graph snap: a node made from a dragged exec wire lands with its exec input level") {
    graph::GraphPanel p;
    p.resize(1100, 700);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    const QString start = p.addNode("event.start");
    REQUIRE(!start.isEmpty());
    rgraph::PaletteEntry branch;
    for (const rgraph::PaletteEntry& e : p.library().Palette(p.document())) if (e.kind == "flow.branch") { branch = e; break; }
    REQUIRE(!branch.kind.empty());
    auto* view = p.findChild<QGraphicsView*>();
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    const QtNodes::NodeId startId = rg->idOf(start.toStdString());
    const QString guid = p.addConnectedNode(branch, startId, QtNodes::PortType::Out, 0, QPointF(400, 300));
    REQUIRE(!guid.isEmpty());
    CHECK(p.document().wires.size() == 1);
    const QtNodes::NodeId branchId = rg->idOf(guid.toStdString());
    // the new node's exec input sits at exactly the source exec output's scene y
    CHECK(execPinSceneY(*rg, startId, false) == execPinSceneY(*rg, branchId, true));
    // and it sits right of the source, x on the grid
    const double x = rg->nodeData(branchId, QtNodes::NodeRole::Position).toPointF().x();
    CHECK(onGrid(x));
    CHECK(x > rg->nodeData(startId, QtNodes::NodeRole::Position).toPointF().x());
}

TEST_CASE("graph snap: straighten levels a three-node exec chain in one undo step") {
    graph::GraphPanel p;
    p.resize(1100, 700);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    const QString a = p.addNode("event.start");
    const QString b = p.addNode("flow.delay", {}, QPointF(220, 0));
    const QString c = p.addNode("flow.delay", {}, QPointF(440, 0));
    REQUIRE(!a.isEmpty());
    REQUIRE(!b.isEmpty());
    REQUIRE(!c.isEmpty());
    REQUIRE(p.connectPins(a, "Then", b, "In"));
    REQUIRE(p.connectPins(b, "Done", c, "In"));
    auto* view = p.findChild<QGraphicsView*>();
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    const QtNodes::NodeId aId = rg->idOf(a.toStdString());
    const QtNodes::NodeId bId = rg->idOf(b.toStdString());
    const QtNodes::NodeId cId = rg->idOf(c.toStdString());
    // crooked, off-grid heights
    rg->setNodeData(aId, QtNodes::NodeRole::Position, QPointF(0, 37));
    rg->setNodeData(bId, QtNodes::NodeRole::Position, QPointF(220, 91));
    rg->setNodeData(cId, QtNodes::NodeRole::Position, QPointF(440, 149));
    for (QGraphicsItem* it : scene->items())
        if (auto* n = qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it)) n->setSelected(true);
    REQUIRE(p.canvasKey(Qt::Key_Q, Qt::NoModifier));
    // both wires end level
    CHECK(execPinSceneY(*rg, aId, false) == execPinSceneY(*rg, bId, true));
    CHECK(execPinSceneY(*rg, bId, false) == execPinSceneY(*rg, cId, true));
    // one undo restores the crooked heights
    p.undo();
    CHECK(rg->nodeData(bId, QtNodes::NodeRole::Position).toPointF().y() == 91);
    CHECK(rg->nodeData(cId, QtNodes::NodeRole::Position).toPointF().y() == 149);
}

TEST_CASE("graph snap: opening a graph keeps off-grid positions; Snap all to grid is one undo step") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath("snap.rgraph.json");
    {
        graph::GraphPanel p;
        p.resize(1100, 700);
        p.show();
        REQUIRE(QTest::qWaitForWindowExposed(&p));
        const QString a = p.addNode("event.start");
        const QString b = p.addNode("flow.branch", {}, QPointF(220, 0));
        REQUIRE(!a.isEmpty());
        REQUIRE(!b.isEmpty());
        auto* scene = dynamic_cast<graph::GraphScene*>(p.findChild<QGraphicsView*>()->scene());
        auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
        rg->setNodeData(rg->idOf(a.toStdString()), QtNodes::NodeRole::Position, QPointF(13.7, 97.3));
        rg->setNodeData(rg->idOf(b.toStdString()), QtNodes::NodeRole::Position, QPointF(211.4, 149.8));
        QString err;
        REQUIRE_MESSAGE(p.saveFile(path, &err), err.toStdString());
    }
    graph::GraphPanel q;
    q.resize(1100, 700);
    q.show();
    REQUIRE(QTest::qWaitForWindowExposed(&q));
    QString err;
    REQUIRE_MESSAGE(q.openFile(path, &err), err.toStdString());
    const rgraph::Node* na = nullptr;
    const rgraph::Node* nb = nullptr;
    for (const rgraph::Node& n : q.document().nodes) {
        if (n.kind == "event.start") na = &n;
        if (n.kind == "flow.branch") nb = &n;
    }
    REQUIRE(na != nullptr);
    REQUIRE(nb != nullptr);
    // loading keeps the off-grid positions exactly
    CHECK(na->x == 13.7);
    CHECK(na->y == 97.3);
    CHECK(nb->x == 211.4);
    CHECK(nb->y == 149.8);
    // Snap all to grid moves them onto the grid ...
    auto* scene = dynamic_cast<graph::GraphScene*>(q.findChild<QGraphicsView*>()->scene());
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    const graph::NodeLayout la = graph::layoutNode(*rg, rg->idOf(na->guid));
    const graph::NodeLayout lb = graph::layoutNode(*rg, rg->idOf(nb->guid));
    const QPointF ta = graph::snapTopLeft(la, QPointF(13.7, 97.3));
    const QPointF tb = graph::snapTopLeft(lb, QPointF(211.4, 149.8));
    q.snapAllToGrid();
    CHECK(na->x == ta.x());
    CHECK(na->y == ta.y());
    CHECK(nb->x == tb.x());
    CHECK(nb->y == tb.y());
    // ... and one undo restores the loaded positions
    q.undo();
    CHECK(na->x == 13.7);
    CHECK(na->y == 97.3);
    CHECK(nb->x == 211.4);
    CHECK(nb->y == 149.8);
}

TEST_CASE("graph snap: with snapping off a drag keeps the exact position") {
    graph::GraphPanel p;
    p.resize(1100, 700);
    p.show();
    REQUIRE(QTest::qWaitForWindowExposed(&p));
    p.setSnapEnabled(false);
    CHECK(!p.snapEnabled());
    p.addNode("event.start");
    const QString branch = p.addNode("flow.branch", {}, QPointF(220, 0));
    REQUIRE(!branch.isEmpty());
    auto* view = p.findChild<QGraphicsView*>();
    auto* scene = dynamic_cast<graph::GraphScene*>(view->scene());
    auto* rg = dynamic_cast<graph::RGraphModel*>(&scene->graphModel());
    const QtNodes::NodeId branchId = rg->idOf(branch.toStdString());
    view->fitInView(scene->itemsBoundingRect().adjusted(-60, -60, 60, 60), Qt::KeepAspectRatio);
    QCoreApplication::processEvents();
    const QPointF before = rg->nodeData(branchId, QtNodes::NodeRole::Position).toPointF();
    const QPoint from = view->mapFromScene(before + QPointF(scene->nodeGeometry().size(branchId).width() / 2.0, 10.0));
    const QPoint to = from + QPoint(41, 29);
    QTest::mouseMove(view->viewport(), from);
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, from);
    for (int i = 1; i <= 5; ++i) { QTest::mouseMove(view->viewport(), from + QPoint(41 * i / 5, 29 * i / 5)); QCoreApplication::processEvents(); }
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, to);
    QCoreApplication::processEvents();
    const QPointF expected = before + (view->mapToScene(to) - view->mapToScene(from));
    const QPointF after = rg->nodeData(branchId, QtNodes::NodeRole::Position).toPointF();
    CHECK(std::abs(after.x() - expected.x()) < 1e-6);
    CHECK(std::abs(after.y() - expected.y()) < 1e-6);
}

namespace {

// A graph file with one node that calls a function of the game.
QString writeCallGraph(const QTemporaryDir& dir, const QString& name) {
    rgraph::Document doc;
    doc.name = name.toStdString();
    rgraph::Node call;
    call.guid = "call1";
    call.kind = "call";
    call.title = "Open";
    call.symbol = "Open1";
    call.props["function"] = "Door.Open";
    doc.nodes.push_back(call);
    const QString path = dir.filePath(name + QStringLiteral(".rgraph.json"));
    QFile f(path);
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(QByteArray::fromStdString(doc.Save()));
    return path;
}

} // namespace

TEST_CASE("graph: a saved, opened or new graph says so to the window, which drops its star") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    graph::GraphPanel p;
    bool starAtLastChange = true;
    int changes = 0;
    QObject::connect(&p, &graph::GraphPanel::changed, &p, [&] { starAtLastChange = p.dirty(); ++changes; });
    p.addNode(QStringLiteral("flow.branch"));
    CHECK(p.dirty());
    CHECK(starAtLastChange);
    QString err;
    REQUIRE(p.saveFile(dir.filePath(QStringLiteral("a.rgraph.json")), &err));
    CHECK_FALSE(starAtLastChange);
    changes = 0;
    REQUIRE(p.openFile(dir.filePath(QStringLiteral("a.rgraph.json")), &err));
    CHECK(changes > 0);
    CHECK_FALSE(starAtLastChange);
    changes = 0;
    p.newGraph();
    CHECK(changes > 0);
    CHECK_FALSE(starAtLastChange);
}

TEST_CASE("graph: opening another graph drops the faults of the one before") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    graph::GraphPanel p;
    QFile f(dir.filePath(QStringLiteral("x.faults.json")));
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("[{\"node\":\"\",\"line\":1,\"message\":\"boom\"}]");
    f.close();
    QString err;
    REQUIRE(p.loadFaultsFile(f.fileName(), &err) == 1);
    CHECK(p.faultCount() == 1);
    REQUIRE(p.openFile(writeCallGraph(dir, QStringLiteral("b")), &err));
    CHECK(p.faultCount() == 0);
    REQUIRE(p.loadFaultsFile(f.fileName(), &err) == 1);
    p.newGraph();
    CHECK(p.faultCount() == 0);
}

TEST_CASE("graph: run faults of an older version of the script are not shown, and go with their file") {
    QTemporaryDir game;
    REQUIRE(game.isValid());
    graph::GraphPanel p;
    p.gameRoot = [&game] { return game.path(); };
    QString err;
    REQUIRE(p.saveFile(game.filePath(QStringLiteral("scripts/g.rgraph.json")), &err));
    const QString script = p.compiledPathInGame();
    REQUIRE(QFileInfo::exists(script));
    QFile f(script + QStringLiteral(".faults.json"));
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("[{\"node\":\"\",\"line\":1,\"message\":\"boom\"}]");
    f.close();
    REQUIRE(f.open(QIODevice::ReadWrite));
    REQUIRE(f.setFileTime(QFileInfo(script).lastModified().addSecs(-60), QFileDevice::FileModificationTime));
    f.close();
    p.pollRunFiles();
    CHECK(p.faultCount() == 0);   // written before this script: an older run
    REQUIRE(f.open(QIODevice::ReadWrite));
    REQUIRE(f.setFileTime(QFileInfo(script).lastModified().addSecs(60), QFileDevice::FileModificationTime));
    f.close();
    p.pollRunFiles();
    CHECK(p.faultCount() == 1);
    REQUIRE(f.remove());
    p.pollRunFiles();
    CHECK(p.faultCount() == 0);
}

TEST_CASE("graph: without the game's API a call of the game is a warning, not an error") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    graph::GraphPanel p;
    QString err;
    REQUIRE(p.openFile(writeCallGraph(dir, QStringLiteral("c")), &err));
    bool apiWarning = false;
    for (const QString& line : p.diagnosticTexts()) {
        CHECK_FALSE(line.contains(QStringLiteral("the game has no function")));
        if (line.contains(QStringLiteral("API is not loaded"))) apiWarning = true;
    }
    CHECK(apiWarning);
}

TEST_CASE("graph: references of another level are one warning; one missing entity stays an error") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    rgraph::Document doc;
    doc.name = "refs";
    for (const char* id : {"e1", "e2"}) {
        rgraph::Node ref;
        ref.guid = std::string("node_") + id;
        ref.kind = "entity.ref";
        ref.symbol = std::string("Ref_") + id;
        ref.props["id"] = id;
        doc.nodes.push_back(ref);
    }
    const QString path = dir.filePath(QStringLiteral("refs.rgraph.json"));
    QFile f(path);
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(QByteArray::fromStdString(doc.Save()));
    f.close();
    graph::GraphPanel p;
    bool hasFirst = false;
    p.findEntity = [&hasFirst](const QString& id, graph::EntityInfo& info) {
        if (!hasFirst || id != QStringLiteral("e1")) return false;
        info.levelId = id;
        return true;
    };
    const auto count = [&p](const QString& what) { return p.diagnosticTexts().filter(what).size(); };
    QString err;
    REQUIRE(p.openFile(path, &err));
    CHECK(count(QStringLiteral("belongs to another map")) == 1);
    CHECK(count(QStringLiteral("no longer exists")) == 0);
    hasFirst = true;
    p.syncEntities();
    CHECK(count(QStringLiteral("belongs to another map")) == 0);
    CHECK(count(QStringLiteral("no longer exists")) == 1);
}
