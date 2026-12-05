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
    const auto outs = pins(*a, false), ins = pins(*b, true);
    if (c.outPortIndex >= outs.size() || c.inPortIndex >= ins.size()) return false;
    w = {a->guid, outs[c.outPortIndex].name, b->guid, ins[c.inPortIndex].name};
    return true;
}

bool RGraphModel::toConnection(const rgraph::Wire& w, ConnectionId& c) const {
    const rgraph::Node* a = doc_.FindNode(w.fromNode);
    const rgraph::Node* b = doc_.FindNode(w.toNode);
    if (!a || !b) return false;
    const auto outs = pins(*a, false), ins = pins(*b, true);
    auto fo = std::find_if(outs.begin(), outs.end(), [&](const rgraph::PinInfo& p) { return p.name == w.fromPin; });
    auto fi = std::find_if(ins.begin(), ins.end(), [&](const rgraph::PinInfo& p) { return p.name == w.toPin; });
    if (fo == outs.end() || fi == ins.end()) return false;
    c = {idOf(a->guid), static_cast<PortIndex>(fo - outs.begin()), idOf(b->guid), static_cast<PortIndex>(fi - ins.begin())};
    return true;
}

std::unordered_set<NodeId> RGraphModel::allNodeIds() const {
    std::unordered_set<NodeId> s;
    for (const auto& kv : ids_) s.insert(kv.first);
    return s;
}

std::unordered_set<ConnectionId> RGraphModel::allConnectionIds(NodeId nodeId) const {
    std::unordered_set<ConnectionId> s;
    const std::string g = guidOf(nodeId);
    for (const rgraph::Wire& w : doc_.wires) {
        if (w.fromNode != g && w.toNode != g) continue;
        ConnectionId c;
        if (toConnection(w, c)) s.insert(c);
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

void RGraphModel::addConnection(ConnectionId c) {
    rgraph::Wire w;
    if (!toWire(c, w)) return;
    // an execution output leads to one node, a data input takes one wire: the new wire replaces the old one
    const rgraph::Node* a = doc_.FindNode(w.fromNode);
    const rgraph::Node* b = doc_.FindNode(w.toNode);
    const auto outs = pins(*a, false), ins = pins(*b, true);
    const bool execOut = outs[c.outPortIndex].IsExec();
    const bool dataIn = !ins[c.inPortIndex].IsExec();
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
    // pasted copies get their own identity: guid and symbol are unique per document
    if (n.guid.empty() || doc_.FindNode(n.guid)) {
        n.guid = doc_.NewGuid();
        n.symbol = doc_.UniqueSymbol(n.title.empty() ? n.symbol : n.title);
    }
    doc_.nodes.push_back(n);
    const NodeId id = registerNode(n, o.contains("id") ? static_cast<NodeId>(o["id"].toInt()) : InvalidNodeId);
    Q_EMIT nodeCreated(id);
}

void RGraphModel::reset() {
    ids_.clear();
    guids_.clear();
    sizes_.clear();
    diag_.clear();
    next_ = 0;
    for (const rgraph::Node& n : doc_.nodes) registerNode(n, InvalidNodeId);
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

} // namespace native::graph
