#include "graph/rgraph_model.h"

#include <QtNodes/internal/NodeData.hpp>
#include <QtNodes/internal/NodeDelegateModel.hpp>
#include <QtNodes/internal/NodeStyle.hpp>

#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

using namespace QtNodes;

namespace native::graph {

namespace {

QColor kindColor(const std::string& kind) {
    if (kind.rfind("event.", 0) == 0) return QColor(140, 40, 40);
    if (kind.rfind("flow.", 0) == 0) return QColor(70, 70, 80);
    if (kind.rfind("var.", 0) == 0) return QColor(40, 80, 120);
    if (kind.rfind("lit.", 0) == 0 || kind.rfind("math.", 0) == 0) return QColor(40, 100, 60);
    return QColor(90, 70, 120);   // calls
}

NodeDataType dataTypeOf(const std::string& t) { return NodeDataType{QString::fromStdString(t), QString::fromStdString(t)}; }

} // namespace

RGraphModel::RGraphModel(rgraph::Document& doc, const rgraph::Library& lib, QObject* parent) : AbstractGraphModel(), doc_(doc), lib_(lib) {
    setParent(parent);
    for (const rgraph::Node& n : doc_.nodes) registerNode(n, InvalidNodeId);
    rebuildOwners();
}

namespace {
std::vector<std::string> splitList(const std::string& s, char sep) {
    std::vector<std::string> r;
    size_t i = 0;
    while (i <= s.size()) {
        const size_t j = s.find(sep, i);
        const std::string part = s.substr(i, j == std::string::npos ? std::string::npos : j - i);
        if (!part.empty()) r.push_back(part);
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return r;
}
} // namespace

void RGraphModel::rebuildOwners() {
    owner_.clear();
    std::vector<const rgraph::Node*> subs;
    for (const rgraph::Node& n : doc_.nodes) if (n.kind == "util.subgraph") subs.push_back(&n);
    std::stable_sort(subs.begin(), subs.end(), [](const rgraph::Node* a, const rgraph::Node* b) { return a->Prop("members").size() > b->Prop("members").size(); });
    for (const rgraph::Node* s : subs)
        for (const std::string& m : splitList(s->Prop("members"), ';'))
            if (m != s->guid && !owner_.count(m) && !owner_.count(s->guid)) owner_[m] = s->guid;   // the outermost group wins
}

std::string RGraphModel::visibleOf(const std::string& guid) const {
    auto it = owner_.find(guid);
    return it == owner_.end() ? guid : it->second;
}

std::vector<RGraphModel::Proxy> RGraphModel::proxies(const rgraph::Node& s, bool input) const {
    std::vector<Proxy> r;
    for (const std::string& e : splitList(s.Prop("pins"), ';')) {
        const auto f = splitList(e, '|');
        if (f.size() != 3 || (f[0] == "i") != input) continue;
        const rgraph::Node* m = doc_.FindNode(f[1]);
        if (!m) continue;
        for (const rgraph::PinInfo& p : pins(*m, input)) if (p.name == f[2]) { r.push_back({f[1], p}); break; }
    }
    return r;
}

NodeId RGraphModel::registerNode(const rgraph::Node& n, NodeId wanted) {
    const NodeId id = wanted == InvalidNodeId ? newNodeId() : wanted;
    next_ = std::max(next_, id + 1);
    ids_[id] = n.guid;
    guids_[n.guid] = id;
    return id;
}

NodeId RGraphModel::idOf(const std::string& guid) const {
    auto it = guids_.find(guid);
    return it == guids_.end() ? InvalidNodeId : it->second;
}
std::string RGraphModel::guidOf(NodeId id) const {
    auto it = ids_.find(id);
    return it == ids_.end() ? std::string() : it->second;
}

std::vector<rgraph::PinInfo> RGraphModel::pins(const rgraph::Node& n, bool input) const {
    std::vector<rgraph::PinInfo> r;
    if (n.kind == "util.subgraph") {
        for (const Proxy& p : proxies(n, input)) r.push_back(p.pin);
        return r;
    }
    for (const rgraph::PinInfo& p : lib_.PinsOf(n, doc_)) if (p.input == input) r.push_back(p);
    return r;
}

std::vector<rgraph::PinInfo> RGraphModel::pinsOf(NodeId id, bool input) const {
    const rgraph::Node* n = nodeOf(id);
    return n ? pins(*n, input) : std::vector<rgraph::PinInfo>();
}

bool RGraphModel::toWire(ConnectionId c, rgraph::Wire& w) const {
    const rgraph::Node* a = doc_.FindNode(guidOf(c.outNodeId));
    const rgraph::Node* b = doc_.FindNode(guidOf(c.inNodeId));
    if (!a || !b) return false;
    // a subgraph's pins stand for pins of its members
    auto end = [&](const rgraph::Node* n, bool input, PortIndex index, std::string& node, std::string& pin) {
        if (n->kind == "util.subgraph") {
            const auto px = proxies(*n, input);
            if (index >= px.size()) return false;
            node = px[index].member;
            pin = px[index].pin.name;
            return true;
        }
        const auto list = pins(*n, input);
        if (index >= list.size()) return false;
        node = n->guid;
        pin = list[index].name;
        return true;
    };
    return end(a, false, c.outPortIndex, w.fromNode, w.fromPin) && end(b, true, c.inPortIndex, w.toNode, w.toPin);
}

bool RGraphModel::toConnection(const rgraph::Wire& w, ConnectionId& c) const {
    const rgraph::Node* a = doc_.FindNode(w.fromNode);
    const rgraph::Node* b = doc_.FindNode(w.toNode);
    if (!a || !b) return false;
    const std::string va = visibleOf(w.fromNode), vb = visibleOf(w.toNode);
    if (va == vb && va != w.fromNode) return false;   // inside a collapsed subgraph
    auto index = [&](const rgraph::Node* n, const std::string& visible, bool input, const std::string& pin, PortIndex& out) {
        if (visible != n->guid) {   // hidden member: the subgraph's boundary pin
            const rgraph::Node* s = doc_.FindNode(visible);
            if (!s) return false;
            const auto px = proxies(*s, input);
            for (size_t i = 0; i < px.size(); ++i) if (px[i].member == n->guid && px[i].pin.name == pin) { out = static_cast<PortIndex>(i); return true; }
            return false;
        }
        const auto list = pins(*n, input);
        auto it = std::find_if(list.begin(), list.end(), [&](const rgraph::PinInfo& p) { return p.name == pin; });
        if (it == list.end()) return false;
        out = static_cast<PortIndex>(it - list.begin());
        return true;
    };
    PortIndex po = 0, pi = 0;
    if (!index(a, va, false, w.fromPin, po) || !index(b, vb, true, w.toPin, pi)) return false;
    c = {idOf(va), po, idOf(vb), pi};
    return true;
}

std::unordered_set<NodeId> RGraphModel::allNodeIds() const {
    std::unordered_set<NodeId> s;
    for (const auto& kv : ids_) if (!owner_.count(kv.second)) s.insert(kv.first);
    return s;
}

std::unordered_set<ConnectionId> RGraphModel::allConnectionIds(NodeId nodeId) const {
    std::unordered_set<ConnectionId> s;
    for (const rgraph::Wire& w : doc_.wires) {
        ConnectionId c;
        if (toConnection(w, c) && (c.outNodeId == nodeId || c.inNodeId == nodeId)) s.insert(c);
    }
    return s;
}

std::unordered_set<ConnectionId> RGraphModel::connections(NodeId nodeId, PortType type, PortIndex index) const {
    std::unordered_set<ConnectionId> s;
    for (const ConnectionId& c : allConnectionIds(nodeId)) {
        if (type == PortType::Out ? (c.outNodeId == nodeId && c.outPortIndex == index) : (c.inNodeId == nodeId && c.inPortIndex == index)) s.insert(c);
    }
    return s;
}

bool RGraphModel::connectionExists(ConnectionId c) const {
    rgraph::Wire w;
    if (!toWire(c, w)) return false;
    return std::find(doc_.wires.begin(), doc_.wires.end(), w) != doc_.wires.end();
}

QString RGraphModel::encodeEntry(const rgraph::PaletteEntry& e) {
    QJsonObject o;
    o["kind"] = QString::fromStdString(e.kind);
    o["title"] = QString::fromStdString(e.title);
    QJsonObject props;
    for (const auto& kv : e.props) props[QString::fromStdString(kv.first)] = QString::fromStdString(kv.second);
    o["props"] = props;
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

NodeId RGraphModel::addNode(QString nodeType) {
    const QJsonObject o = QJsonDocument::fromJson(nodeType.toUtf8()).object();
    if (o["kind"].toString().isEmpty()) return InvalidNodeId;
    rgraph::PaletteEntry e;
    e.kind = o["kind"].toString().toStdString();
    e.title = o["title"].toString().toStdString();
    const QJsonObject props = o["props"].toObject();
    for (auto it = props.begin(); it != props.end(); ++it) e.props[it.key().toStdString()] = it.value().toString().toStdString();
    return addPaletteNode(e, QPointF());
}

NodeId RGraphModel::addPaletteNode(const rgraph::PaletteEntry& entry, QPointF pos) {
    rgraph::Node n = lib_.MakeNode(entry, doc_);
    n.x = pos.x();
    n.y = pos.y();
    doc_.nodes.push_back(n);
    const NodeId id = registerNode(n, InvalidNodeId);
    Q_EMIT nodeCreated(id);
    return id;
}

bool RGraphModel::connectionPossible(ConnectionId c) const {
    rgraph::Wire w;
    if (!toWire(c, w)) return false;
    if (connectionExists(c)) return false;
    return rgraph::CanConnect(doc_, lib_, w.fromNode, w.fromPin, w.toNode, w.toPin);
}

QString RGraphModel::whyNot(ConnectionId c) const {
    rgraph::Wire w;
    if (!toWire(c, w) || connectionExists(c)) return {};
    std::string why;
    if (rgraph::CanConnect(doc_, lib_, w.fromNode, w.fromPin, w.toNode, w.toPin, &why)) return {};
    return QString::fromStdString(why);
}

QString RGraphModel::pinTip(NodeId id, PortType type, PortIndex index) const {
    const rgraph::Node* n = nodeOf(id);
    const auto pins = pinsOf(id, type == PortType::In);
    if (!n || index >= pins.size()) return {};
    const rgraph::PinInfo& p = pins[index];
    QString text = QString::fromStdString(rgraph::PrettyName(p.name));
    text += p.IsExec() ? QStringLiteral("  (execution)") : QStringLiteral("  (%1)").arg(QString::fromStdString(p.type));
    if (n->kind == "call")
        if (const rgraph::FunctionSig* f = lib_.FindFunction(n->Prop("function")); f && !f->doc.empty()) text += QStringLiteral("\n\n") + QString::fromStdString(f->doc);
    return text;
}

void RGraphModel::addConnection(ConnectionId c) {
    rgraph::Wire w;
    if (!toWire(c, w)) return;
    // an execution output leads to one node, a data input takes one wire: the new wire replaces the old one
    const rgraph::Node* a = doc_.FindNode(w.fromNode);
    const rgraph::Node* b = doc_.FindNode(w.toNode);
    const auto outs = pins(*a, false), ins = pins(*b, true);
    const auto po = std::find_if(outs.begin(), outs.end(), [&](const rgraph::PinInfo& p) { return p.name == w.fromPin; });
    const auto pi = std::find_if(ins.begin(), ins.end(), [&](const rgraph::PinInfo& p) { return p.name == w.toPin; });
    if (po == outs.end() || pi == ins.end()) return;
    const bool execOut = po->IsExec();
    const bool dataIn = !pi->IsExec();
    std::vector<rgraph::Wire> old;
    for (const rgraph::Wire& x : doc_.wires) {
        if ((execOut && x.fromNode == w.fromNode && x.fromPin == w.fromPin) || (dataIn && x.toNode == w.toNode && x.toPin == w.toPin)) old.push_back(x);
    }
    for (const rgraph::Wire& x : old) {
        ConnectionId oc;
        if (!toConnection(x, oc)) continue;
        doc_.wires.erase(std::find(doc_.wires.begin(), doc_.wires.end(), x));
        Q_EMIT connectionDeleted(oc);
    }
    doc_.wires.push_back(w);
    Q_EMIT connectionCreated(c);
}

bool RGraphModel::deleteConnection(ConnectionId c) {
    rgraph::Wire w;
    if (!toWire(c, w)) return false;
    auto it = std::find(doc_.wires.begin(), doc_.wires.end(), w);
    if (it == doc_.wires.end()) return false;
    doc_.wires.erase(it);
    Q_EMIT connectionDeleted(c);
    return true;
}

bool RGraphModel::deleteNode(NodeId id) {
    const std::string g = guidOf(id);
    if (g.empty()) return false;
    if (const rgraph::Node* sg = doc_.FindNode(g); sg && sg->kind == "util.subgraph") { removeSubgraph(id); return true; }
    for (const ConnectionId& c : allConnectionIds(id)) deleteConnection(c);
    doc_.nodes.erase(std::remove_if(doc_.nodes.begin(), doc_.nodes.end(), [&](const rgraph::Node& n) { return n.guid == g; }), doc_.nodes.end());
    ids_.erase(id);
    guids_.erase(g);
    sizes_.erase(id);
    Q_EMIT nodeDeleted(id);
    return true;
}

QVariant RGraphModel::nodeData(NodeId id, NodeRole role) const {
    const rgraph::Node* n = doc_.FindNode(guidOf(id));
    if (!n) return {};
    switch (role) {
    case NodeRole::Type: return QString::fromStdString(n->kind);
    case NodeRole::Position: return QPointF(n->x, n->y);
    case NodeRole::Size: { auto it = sizes_.find(id); return it == sizes_.end() ? QSize(120, 60) : it->second; }
    case NodeRole::CaptionVisible: return true;
    case NodeRole::Caption: return QString::fromStdString(n->title.empty() ? lib_.DefaultTitle(*n) : n->title);
    case NodeRole::Style: {
        NodeStyle s;
        const QColor base = kindColor(n->kind);
        s.GradientColor0 = base.lighter(130);
        s.GradientColor1 = base;
        s.GradientColor2 = base.darker(120);
        s.GradientColor3 = base.darker(140);
        s.FontColor = QColor(232, 232, 236);          // pin labels: the painter draws the body and the title itself
        s.FontColorFaded = QColor(140, 142, 150);
        return s.toJson().toVariantMap();
    }
    case NodeRole::InternalData: return QJsonObject();
    case NodeRole::InPortCount: return static_cast<unsigned>(pins(*n, true).size());
    case NodeRole::OutPortCount: return static_cast<unsigned>(pins(*n, false).size());
    case NodeRole::Widget: return QVariant::fromValue<QWidget*>(nullptr);
    case NodeRole::ValidationState: {
        NodeValidationState v;
        auto it = diag_.find(n->guid);
        if (it != diag_.end()) {
            v._state = it->second.first == 2 ? NodeValidationState::State::Error : NodeValidationState::State::Warning;
            v._stateMessage = it->second.second;
        }
        return QVariant::fromValue(v);
    }
    case NodeRole::LabelVisible: return false;
    default: return {};
    }
}

bool RGraphModel::setNodeData(NodeId id, NodeRole role, QVariant value) {
    rgraph::Node* n = doc_.FindNode(guidOf(id));
    if (!n) return false;
    switch (role) {
    case NodeRole::Position: {
        const QPointF p = value.toPointF();
        n->x = p.x();
        n->y = p.y();
        Q_EMIT nodePositionUpdated(id);
        return true;
    }
    case NodeRole::Size: sizes_[id] = value.toSize(); return true;
    case NodeRole::Caption: n->title = value.toString().toStdString(); Q_EMIT nodeUpdated(id); return true;
    default: return false;
    }
}

QVariant RGraphModel::portData(NodeId id, PortType type, PortIndex index, PortRole role) const {
    const rgraph::Node* n = doc_.FindNode(guidOf(id));
    if (!n || type == PortType::None) return {};
    const auto list = pins(*n, type == PortType::In);
    if (index >= list.size()) return {};
    const rgraph::PinInfo& p = list[index];
    switch (role) {
    case PortRole::DataType: return QVariant::fromValue(dataTypeOf(p.type));
    case PortRole::ConnectionPolicyRole: {
        // an execution output and a data input take one wire; an execution input (a join) and a data output take many
        const bool one = p.IsExec() ? !p.input : p.input;
        return QVariant::fromValue(one ? ConnectionPolicy::One : ConnectionPolicy::Many);
    }
    case PortRole::CaptionVisible: return true;
    case PortRole::Caption: {
        return QString::fromStdString(p.name);   // the pin's colour says the type
    }
    default: return {};
    }
}

QJsonObject RGraphModel::saveNode(NodeId id) const {
    const rgraph::Node* n = doc_.FindNode(guidOf(id));
    if (!n) return {};
    QJsonObject o;
    o["guid"] = QString::fromStdString(n->guid);
    o["kind"] = QString::fromStdString(n->kind);
    o["title"] = QString::fromStdString(n->title);
    o["symbol"] = QString::fromStdString(n->symbol);
    o["position"] = QJsonObject{{"x", n->x}, {"y", n->y}};
    QJsonObject props;
    for (const auto& kv : n->props) props[QString::fromStdString(kv.first)] = QString::fromStdString(kv.second);
    o["props"] = props;
    return o;
}

void RGraphModel::loadNode(const QJsonObject& o) {
    rgraph::Node n;
    n.guid = o["guid"].toString().toStdString();
    n.kind = o["kind"].toString().toStdString();
    n.title = o["title"].toString().toStdString();
    n.symbol = o["symbol"].toString().toStdString();
    n.x = o["position"]["x"].toDouble();
    n.y = o["position"]["y"].toDouble();
    const QJsonObject props = o["props"].toObject();
    for (auto it = props.begin(); it != props.end(); ++it) n.props[it.key().toStdString()] = it.value().toString().toStdString();
    const bool subgraph = n.kind == "util.subgraph";
    if (subgraph && (n.guid.empty() || doc_.FindNode(n.guid))) return;   // a pasted copy of a group would share its members
    // pasted copies get their own identity: guid and symbol are unique per document
    if (n.guid.empty() || doc_.FindNode(n.guid)) {
        n.guid = doc_.NewGuid();
        n.symbol = doc_.UniqueSymbol(n.title.empty() ? n.symbol : n.title);
    }
    doc_.nodes.push_back(n);
    const NodeId id = registerNode(n, o.contains("id") ? static_cast<NodeId>(o["id"].toInt()) : InvalidNodeId);
    if (subgraph) { showCollapsed(id, splitList(n.Prop("members"), ';')); return; }   // undo of an ungroup
    Q_EMIT nodeCreated(id);
}

void RGraphModel::reset() {
    ids_.clear();
    guids_.clear();
    sizes_.clear();
    diag_.clear();
    next_ = 0;
    for (const rgraph::Node& n : doc_.nodes) registerNode(n, InvalidNodeId);
    rebuildOwners();
    Q_EMIT modelReset();
}

void RGraphModel::dropDeadWires(const std::string& guid) {
    std::vector<rgraph::Wire> dead;
    for (const rgraph::Wire& w : doc_.wires) {
        if (w.fromNode != guid && w.toNode != guid) continue;
        const rgraph::Node* a = doc_.FindNode(w.fromNode);
        const rgraph::Node* b = doc_.FindNode(w.toNode);
        bool ok = a && b;
        if (ok) {
            const auto outs = pins(*a, false), ins = pins(*b, true);
            ok = std::any_of(outs.begin(), outs.end(), [&](const rgraph::PinInfo& p) { return p.name == w.fromPin; }) &&
                 std::any_of(ins.begin(), ins.end(), [&](const rgraph::PinInfo& p) { return p.name == w.toPin; }) &&
                 rgraph::CanConnect(doc_, lib_, w.fromNode, w.fromPin, w.toNode, w.toPin);
        }
        if (!ok) dead.push_back(w);
    }
    for (const rgraph::Wire& w : dead) {
        doc_.wires.erase(std::find(doc_.wires.begin(), doc_.wires.end(), w));
        // the connection's port indices are those of the node *before* the change; the scene removes it by id
    }
}

void RGraphModel::nodeChanged(const std::string& guid) {
    if (idOf(guid) == InvalidNodeId) return;
    // Pins may have moved or vanished: drop the wires that no longer fit, then rebuild the scene from the model (simple and always consistent).
    dropDeadWires(guid);
    Q_EMIT modelReset();
}

void RGraphModel::variablesChanged() {
    for (rgraph::Node& n : doc_.nodes) if (n.kind == "var.get" || n.kind == "var.set") dropDeadWires(n.guid);
    Q_EMIT modelReset();
}

void RGraphModel::setDiagnostics(const std::vector<rgraph::Diagnostic>& d) {
    std::unordered_map<std::string, std::pair<int, QString>> next;
    for (const rgraph::Diagnostic& x : d) {
        if (x.nodeGuid.empty()) continue;
        const int sev = x.severity == rgraph::Diagnostic::Severity::Error ? 2 : 1;
        auto& e = next[x.nodeGuid];
        if (sev > e.first) e = {sev, QString::fromStdString(x.message)};
    }
    if (next == diag_) return;
    std::unordered_set<std::string> touched;
    for (const auto& kv : next) touched.insert(kv.first);
    for (const auto& kv : diag_) touched.insert(kv.first);
    diag_ = std::move(next);
    for (const std::string& g : touched) { const NodeId id = idOf(g); if (id != InvalidNodeId) Q_EMIT nodeUpdated(id); }
}

QtNodes::NodeFlags RGraphModel::nodeFlags(NodeId id) const {
    const rgraph::Node* n = doc_.FindNode(guidOf(id));
    if (n && n->kind == "util.comment") return QtNodes::NodeFlags(QtNodes::NodeFlag::Resizable | QtNodes::NodeFlag::Backdrop);
    if (n && n->kind == "util.subgraph") return QtNodes::NodeFlags(QtNodes::NodeFlag::Container);
    return QtNodes::NodeFlags(QtNodes::NodeFlag::NoFlags);
}

void RGraphModel::resizeBox(NodeId id, QPointF delta) {
    rgraph::Node* n = doc_.FindNode(guidOf(id));
    if (!n || n->kind != "util.comment") return;
    const auto num = [&](const char* key, double def) { try { return std::stod(n->Prop(key, "")); } catch (...) { return def; } };
    const double w = std::max(120.0, num("w", 260) + delta.x());
    const double h = std::max(48.0, num("h", 140) + delta.y());
    n->props["w"] = std::to_string(int(std::lround(w)));
    n->props["h"] = std::to_string(int(std::lround(h)));
    Q_EMIT nodePositionUpdated(id);   // marks the document dirty
}

void RGraphModel::showCollapsed(NodeId sg, const std::vector<std::string>& members) {
    std::unordered_set<ConnectionId> old;
    std::vector<NodeId> hide;
    for (const std::string& g : members) {
        const NodeId id = idOf(g);
        if (id == InvalidNodeId || owner_.count(g)) continue;   // already hidden
        hide.push_back(id);
        for (const ConnectionId& c : allConnectionIds(id)) old.insert(c);
    }
    rebuildOwners();
    for (const ConnectionId& c : old) Q_EMIT connectionDeleted(c);
    for (NodeId id : hide) Q_EMIT nodeDeleted(id);
    Q_EMIT nodeCreated(sg);
    std::unordered_set<ConnectionId> fresh;
    for (const rgraph::Wire& w : doc_.wires) {
        ConnectionId c;
        if (toConnection(w, c) && (c.outNodeId == sg || c.inNodeId == sg)) fresh.insert(c);
    }
    for (const ConnectionId& c : fresh) Q_EMIT connectionCreated(c);
}

void RGraphModel::removeSubgraph(NodeId sg) {
    const std::string g = guidOf(sg);
    std::vector<std::string> held;
    for (const auto& kv : owner_) if (kv.second == g) held.push_back(kv.first);
    const auto gone = allConnectionIds(sg);
    for (const ConnectionId& c : gone) Q_EMIT connectionDeleted(c);
    doc_.nodes.erase(std::remove_if(doc_.nodes.begin(), doc_.nodes.end(), [&](const rgraph::Node& n) { return n.guid == g; }), doc_.nodes.end());
    ids_.erase(sg);
    guids_.erase(g);
    sizes_.erase(sg);
    rebuildOwners();
    Q_EMIT nodeDeleted(sg);
    std::unordered_set<NodeId> shown;
    for (const std::string& m : held) {
        if (owner_.count(m)) continue;   // still inside a larger group
        const NodeId id = idOf(m);
        if (id == InvalidNodeId) continue;
        shown.insert(id);
        Q_EMIT nodeCreated(id);
    }
    std::unordered_set<ConnectionId> fresh;
    for (const rgraph::Wire& w : doc_.wires) {
        ConnectionId c;
        if (toConnection(w, c) && (shown.count(c.outNodeId) || shown.count(c.inNodeId))) fresh.insert(c);
    }
    for (const ConnectionId& c : fresh) Q_EMIT connectionCreated(c);
}

NodeId RGraphModel::collapse(const std::vector<std::string>& guids) {
    std::vector<std::string> members;
    auto add = [&](const std::string& g) { if (std::find(members.begin(), members.end(), g) == members.end()) members.push_back(g); };
    for (const std::string& g : guids) {
        const rgraph::Node* n = doc_.FindNode(g);
        if (!n || owner_.count(g)) continue;
        add(g);
        if (n->kind == "util.subgraph") for (const std::string& m : splitList(n->Prop("members"), ';')) add(m);   // groups nest
    }
    if (members.empty()) return InvalidNodeId;
    const auto in = [&](const std::string& g) { return std::find(members.begin(), members.end(), g) != members.end(); };
    std::string pinList;
    std::vector<std::string> seen;
    double sx = 0, sy = 0;
    int count = 0;
    for (const std::string& g : members) if (const rgraph::Node* n = doc_.FindNode(g)) { sx += n->x; sy += n->y; ++count; }
    for (const rgraph::Wire& w : doc_.wires) {
        const bool a = in(w.fromNode), b = in(w.toNode);
        if (a == b) continue;
        const std::string key = (a ? "o|" + w.fromNode + "|" + w.fromPin : "i|" + w.toNode + "|" + w.toPin);
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
        seen.push_back(key);
        pinList += (pinList.empty() ? "" : ";") + key;
    }
    rgraph::Node s;
    s.guid = doc_.NewGuid();
    s.kind = "util.subgraph";
    s.title = "Subgraph";
    s.symbol = doc_.UniqueSymbol("Subgraph");
    s.x = count ? sx / count : 0;
    s.y = count ? sy / count : 0;
    std::string list;
    for (const std::string& g : members) list += (list.empty() ? "" : ";") + g;
    s.props["members"] = list;
    s.props["pins"] = pinList;
    doc_.nodes.push_back(s);
    const NodeId id = registerNode(s, InvalidNodeId);
    showCollapsed(id, members);
    return id;
}

} // namespace native::graph
