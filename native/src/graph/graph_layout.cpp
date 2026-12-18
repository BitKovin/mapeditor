#include "graph/graph_layout.h"

#include "graph/rgraph_model.h"

#include <QtNodes/internal/Definitions.hpp>

#include <QFontMetricsF>
#include <QGuiApplication>

#include <algorithm>
#include <cmath>

using namespace QtNodes;

namespace native::graph {

namespace look {

namespace {
QFont make(int px, QFont::Weight weight, bool italic) {
    QFont f = QGuiApplication::font();
    f.setFamilies({QStringLiteral("Segoe UI"), QStringLiteral("Roboto"), QStringLiteral("Noto Sans"), QStringLiteral("DejaVu Sans"), f.family()});   // a neutral sans, the same on every machine
    f.setPixelSize(px);
    f.setWeight(weight);
    f.setItalic(italic);
    return f;
}
} // namespace

QFont titleFont() { return make(12, QFont::DemiBold, false); }
QFont subtitleFont() { return make(11, QFont::Normal, true); }
QFont pinFont() { return make(12, QFont::Normal, false); }
QFont valueFont() { return make(11, QFont::Normal, false); }
QFont symbolFont() { return make(24, QFont::Bold, false); }

QColor canvas() { return QColor(37, 38, 41); }
QColor body() { return QColor(30, 31, 33); }
QColor text() { return QColor(218, 219, 222); }
QColor titleText() { return QColor(236, 236, 238); }
QColor accent() { return QColor(0x3b, 0x8e, 0xea); }

QColor typeColor(const QString& type) {
    if (type == QLatin1String("exec")) return QColor(245, 245, 245);
    if (type == QLatin1String("bool")) return QColor(176, 24, 24);
    if (type.startsWith(QLatin1String("int")) || type.startsWith(QLatin1String("uint"))) return QColor(31, 222, 172);
    if (type == QLatin1String("float") || type == QLatin1String("double")) return QColor(150, 235, 64);
    if (type == QLatin1String("string")) return QColor(236, 40, 196);
    if (type.startsWith(QLatin1String("Entity"))) return QColor(0, 166, 238);
    if (type.startsWith(QLatin1String("vec"))) return QColor(246, 196, 40);
    if (type.startsWith(QLatin1String("quat"))) return QColor(158, 176, 255);
    if (type.startsWith(QLatin1String("mat"))) return QColor(242, 128, 40);
    return QColor::fromHsv(static_cast<int>(qHash(type) % 360), 150, 225);   // other types: a stable colour per name
}

} // namespace look

namespace {

struct Metrics {
    QFontMetricsF title{look::titleFont()}, sub{look::subtitleFont()}, pin{look::pinFont()}, value{look::valueFont()}, symbol{look::symbolFont()};
};
const Metrics& metrics() {
    static const Metrics m;
    return m;
}

QString q(const std::string& s) { return QString::fromStdString(s); }

QColor headerColor(const std::string& k, bool pure) {
    if (k == "event.start" || k == "event.custom") return QColor(134, 4, 4);
    if (k == "call") return pure ? QColor(90, 126, 84) : QColor(63, 103, 131);
    if (k == "event.subscribe" || k == "event.wait" || k == "flow.call") return QColor(63, 103, 131);
    if (k == "flow.return") return QColor(104, 60, 140);
    if (k == "util.comment") return QColor(64, 66, 70);
    if (k == "util.subgraph") return QColor(84, 80, 112);
    return QColor(118, 118, 120);   // flow control and everything else
}

QString opSymbol(const std::string& op) {
    static const std::pair<const char*, const char*> t[] = {{"+", "+"}, {"-", "−"}, {"*", "×"}, {"/", "÷"}, {"%", "%"}, {"<", "<"}, {"<=", "≤"},
                                                            {">", ">"}, {">=", "≥"}, {"==", "=="}, {"!=", "≠"}, {"&&", "AND"}, {"||", "OR"}};
    for (const auto& [a, b] : t) if (op == a) return QString::fromUtf8(b);
    return q(op);
}

// width a pin occupies from its edge inwards: inset, pin, gap, label, value box
double sideWidth(const PinSlot& s) {
    const Metrics& m = metrics();
    double x = look::kPinInset + look::kLabelGap;
    bool any = false;
    if (s.showLabel && !s.label.isEmpty()) { x += m.pin.horizontalAdvance(s.label); any = true; }
    if (s.editable || !s.value.isEmpty()) { x += (any ? 6.0 : 0.0) + (s.boolValue ? 12.0 : std::max(28.0, std::min(110.0, m.value.horizontalAdvance(s.value) + 10.0))); any = true; }
    return any ? x : look::kPinInset + 8.0;
}

// rows of pins below `top`: inputs on the left edge, outputs on the right edge, row i holds input i and output i
void placeRows(NodeLayout& L, double top) {
    const Metrics& m = metrics();
    const double w = L.size.width();
    const double capH = m.pin.capHeight();
    auto place = [&](PinSlot& s, bool input) {
        const double y = top + look::kRow * (s.index + 0.5);
        s.pos = QPointF(input ? look::kPinInset : w - look::kPinInset, y);
        const double lw = (s.showLabel && !s.label.isEmpty()) ? m.pin.horizontalAdvance(s.label) : 0.0;
        double x = input ? look::kPinInset + look::kLabelGap : w - look::kPinInset - look::kLabelGap - lw;
        s.labelPos = QPointF(x, std::round(y + capH / 2.0));
        if (s.editable || !s.value.isEmpty()) {
            const double bx = input ? x + (lw > 0 ? lw + 6.0 : 0.0) : x - 6.0;
            if (s.boolValue) s.valueBox = QRectF(bx, y - 6.0, 12.0, 12.0);
            else s.valueBox = QRectF(bx, y - 8.0, std::max(28.0, std::min(110.0, m.value.horizontalAdvance(s.value) + 10.0)), 16.0);
        }
    };
    for (PinSlot& s : L.in) place(s, true);
    for (PinSlot& s : L.out) place(s, false);
}

double rowsWidth(const NodeLayout& L, double gap) {
    double w = 0;
    const size_t rows = std::max(L.in.size(), L.out.size());
    for (size_t i = 0; i < rows; ++i) {
        const double a = i < L.in.size() ? sideWidth(L.in[i]) : 0.0;
        const double b = i < L.out.size() ? sideWidth(L.out[i]) : 0.0;
        w = std::max(w, a + b + ((a > 0 && b > 0) ? gap : 0.0));
    }
    return w;
}

double even(double v) { return 2.0 * std::ceil(v / 2.0); }

} // namespace

NodeLayout layoutNode(const RGraphModel& model, NodeId id) {
    NodeLayout L;
    const rgraph::Node* n = model.nodeOf(id);
    if (!n) { L.size = QSizeF(80, 40); return L; }
    const Metrics& m = metrics();
    const std::string& k = n->kind;
    const rgraph::Library& lib = model.library();
    L.latent = lib.IsLatent(*n);
    L.title = model.nodeData(id, NodeRole::Caption).toString();

    auto makeSlots = [&](bool input) {
        std::vector<PinSlot> r;
        const auto pins = model.pinsOf(id, input);
        const rgraph::FunctionSig* fn = k == "call" ? lib.FindFunction(n->Prop("function")) : nullptr;
        bool receiver = input && fn && fn->method;   // a method's first data input is its Target (Unreal's name for it)
        for (size_t i = 0; i < pins.size(); ++i) {
            const rgraph::PinInfo& p = pins[i];
            PinSlot s;
            s.index = static_cast<int>(i);
            s.name = s.label = q(p.name);
            s.type = q(p.type);
            s.exec = p.IsExec();
            s.showLabel = !(s.exec && (p.name == "In" || p.name == "Then" || p.name == "Out" || p.name == "Exec"));
            if (receiver && !s.exec) { s.label = QStringLiteral("Target"); receiver = false; }
            if (input && !s.exec) {
                s.value = q(n->Prop(p.name, p.defaultText));
                const bool basic = p.type == "bool" || p.type == "string" || p.type == "float" || p.type == "double" || p.type == "vec3"
                                   || p.type.rfind("int", 0) == 0 || p.type.rfind("uint", 0) == 0;
                s.editable = basic;
                if (p.type == "bool" && s.value.isEmpty()) s.value = QStringLiteral("false");
                s.boolValue = p.type == "bool" && (s.value == QLatin1String("true") || s.value == QLatin1String("false"));
            }
            r.push_back(s);
        }
        return r;
    };
    L.in = makeSlots(true);
    L.out = makeSlots(false);
    const size_t rows = std::max(L.in.size(), L.out.size());

    // ---- reroute knot: a small pill, the wire enters on the left and leaves on the right
    if (k == "util.reroute") {
        L.shape = NodeLayout::Shape::Knot;
        L.size = QSizeF(24, 14);
        L.header = look::typeColor(L.in.empty() ? QStringLiteral("exec") : L.in[0].type);
        for (PinSlot& s : L.in) { s.pos = QPointF(4, 7); s.showLabel = false; s.value.clear(); s.editable = false; }
        for (PinSlot& s : L.out) { s.pos = QPointF(20, 7); s.showLabel = false; }
        return L;
    }

    // ---- comment note: header only
    if (k == "util.comment") {
        L.shape = NodeLayout::Shape::Note;
        L.title = q(n->Prop("text", "Comment"));
        L.header = headerColor(k, false);
        const auto num = [&](const char* key, double def) { try { return std::stod(n->Prop(key, "")); } catch (...) { return def; } };
        L.size = QSizeF(std::max(120.0, num("w", 260)), std::max(48.0, num("h", 140)));
        L.headerH = look::kHeader;
        L.titlePos = QPointF(10, std::round(look::kHeader / 2 + m.title.capHeight() / 2));
        return L;
    }

    // ---- getters (variable, entity reference, literal): a coloured top line and one output row
    const bool literal = k.rfind("lit.", 0) == 0;
    if (k == "var.get" || k == "entity.ref" || literal) {
        L.shape = NodeLayout::Shape::Variable;
        L.headerH = look::kBar;
        L.title.clear();   // the label is the output pin's
        L.header = look::typeColor(L.out.empty() ? QString() : L.out[0].type);
        PinSlot* o = L.out.empty() ? nullptr : &L.out[0];
        if (o) {
            o->label = k == "var.get" ? q(n->Prop("var")) : model.nodeData(id, NodeRole::Caption).toString();
            o->showLabel = !literal;
        }
        double inner = o && !literal ? m.pin.horizontalAdvance(o->label) : 0.0;
        QString value;
        if (literal) {
            value = q(n->Prop("value"));
            if (k == "lit.string") value = QLatin1Char('"') + value + QLatin1Char('"');
            inner = k == "lit.bool" ? 12.0 : std::min(110.0, m.value.horizontalAdvance(value) + 10.0);
        }
        L.size = QSizeF(even(std::max(64.0, 12.0 + inner + look::kLabelGap + look::kPinInset)), look::kBar + 2.0 + look::kRow);
        placeRows(L, look::kBar + 1.0);
        if (literal && o) {   // the constant sits in a value box on the left, the output pin on the right
            L.symbol = value;
            const double y = o->pos.y();
            L.out[0].valueBox = k == "lit.bool" ? QRectF(12, y - 6, 12, 12) : QRectF(12, y - 8, inner, 16);
            L.out[0].value = k == "lit.bool" ? q(n->Prop("value")) : value;
            L.out[0].boolValue = k == "lit.bool";
        }
        return L;
    }

    // ---- compact operators: no header, a big symbol, unlabeled pins
    if (k == "math.binop" || k == "math.neg" || k == "math.not") {
        L.shape = NodeLayout::Shape::Compact;
        L.symbol = k == "math.not" ? QStringLiteral("NOT") : k == "math.neg" ? QStringLiteral("−x") : opSymbol(n->Prop("op"));
        for (PinSlot& s : L.in) s.showLabel = false;
        for (PinSlot& s : L.out) s.showLabel = false;
        double left = 0, right = 0;
        for (const PinSlot& s : L.in) left = std::max(left, sideWidth(s));
        for (const PinSlot& s : L.out) right = std::max(right, sideWidth(s));
        const double sym = m.symbol.horizontalAdvance(L.symbol);
        L.size = QSizeF(even(std::max(76.0, left + right + sym + 20.0)), 10.0 + look::kRow * rows);
        placeRows(L, 5.0);
        L.symbolPos = QPointF(std::round(left + (L.size.width() - left - right - sym) / 2.0), std::round(L.size.height() / 2.0 + m.symbol.capHeight() / 2.0));
        return L;
    }

    // ---- full nodes: coloured header with icon, title and optional subtitle
    L.shape = NodeLayout::Shape::Full;
    double gap = 20.0;
    if (k == "var.set") {   // SET: a coloured top line instead of a header, "SET" centred above the rows
        L.shape = NodeLayout::Shape::Variable;
        L.title = QStringLiteral("SET");
        L.header = look::typeColor(L.in.size() > 1 ? L.in[1].type : QString());
        for (PinSlot& s : L.in) if (!s.exec) s.label = q(n->Prop("var"));
        for (PinSlot& s : L.out) if (!s.exec) s.showLabel = false;
        L.headerH = 8.0;
        gap = 24.0;
    } else {
        L.header = headerColor(k, n->Prop("pure") == "1");
        if (k == "event.start" || k == "event.custom") L.icon = NodeLayout::Icon::Event;
        if (k == "call" || k == "flow.call" || k == "event.subscribe" || k == "event.wait") L.icon = NodeLayout::Icon::Function;
        if (k == "event.custom") L.subtitle = QStringLiteral("Custom Event");
        if (k == "event.subscribe" || k == "event.wait") L.subtitle = QStringLiteral("Target is ") + q(n->Prop("class", "Entity"));
        if (k == "call") {
            const std::string fname = n->Prop("function");
            QString t = L.title;
            if (t.endsWith(QLatin1String(" (pure)"))) t.chop(7);
            const rgraph::FunctionSig* f = lib.FindFunction(fname);
            const size_t dot = fname.find('.');
            if (f && f->method && dot != std::string::npos) {
                if (t == q(fname)) t = q(fname.substr(dot + 1));
                L.subtitle = QStringLiteral("Target is ") + q(fname.substr(0, dot));
                // a reference wired into the target: say which entity ("Target is door01"), like Unreal does
                for (const PinSlot& s : L.in) {
                    if (s.exec) continue;
                    for (const auto& c : model.connections(id, PortType::In, static_cast<PortIndex>(s.index))) {
                        const rgraph::Node* src = model.nodeOf(c.outNodeId);
                        if (src && src->kind == "entity.ref" && !src->title.empty()) L.subtitle = QStringLiteral("Target is ") + q(src->title);
                    }
                    break;
                }
            }
            L.title = t;
        }
        if (k == "util.subgraph") {   // a group: its pins are the wires that cross its border
            int count = 0;
            const std::string list = n->Prop("members");
            for (size_t i = 0; i < list.size(); ++i) if (list[i] == ';') ++count;
            L.subtitle = QStringLiteral("%1 nodes").arg(list.empty() ? 0 : count + 1);
            for (PinSlot& s : L.in) { s.value.clear(); s.boolValue = false; s.editable = false; }
        }
        L.headerH = L.subtitle.isEmpty() ? look::kHeader : look::kHeader2;
    }
    const double titleX = L.icon == NodeLayout::Icon::None ? 10.0 : 28.0;
    double headW = titleX + std::max(m.title.horizontalAdvance(L.title), L.subtitle.isEmpty() ? 0.0 : m.sub.horizontalAdvance(L.subtitle)) + 14.0;
    if (L.shape == NodeLayout::Shape::Variable) headW = m.title.horizontalAdvance(L.title) + 2 * 40.0;   // clear of the exec pins
    const double width = even(std::max({headW, rowsWidth(L, gap), 84.0}));
    const bool counted = k == "flow.sequence" || k == "flow.switch" || k == "event.custom" || (k == "flow.parallel" && n->Prop("mode") != "branch");
    const size_t shownRows = rows + (counted ? 1 : 0);
    const double height = shownRows == 0 ? L.headerH + 10.0 : L.headerH + look::kRowsTop + look::kRow * shownRows + look::kRowsBottom;
    L.size = QSizeF(width, height);
    placeRows(L, L.headerH + look::kRowsTop);
    if (counted) {
        L.addRow = QRectF(10.0, L.headerH + look::kRowsTop + look::kRow * rows + 2.0, width - 20.0, look::kRow - 4.0);
        L.addLabel = k == "flow.switch" ? QStringLiteral("+ Add case") : k == "event.custom" ? QStringLiteral("+ Add parameter") : QStringLiteral("+ Add pin");
    }
    if (L.shape == NodeLayout::Shape::Variable) {
        L.titlePos = QPointF(std::round((width - m.title.horizontalAdvance(L.title)) / 2.0), std::round(look::kBar + 9.0 + m.title.capHeight() / 2.0));
    } else if (L.subtitle.isEmpty()) {
        L.titlePos = QPointF(titleX, std::round(L.headerH / 2.0 + m.title.capHeight() / 2.0));
    } else {
        L.titlePos = QPointF(titleX, std::round(12.0 + m.title.capHeight() / 2.0));
        L.subtitlePos = QPointF(titleX, std::round(27.0 + m.sub.capHeight() / 2.0));
    }
    return L;
}

QPointF anchorOffset(const NodeLayout& L) {
    if (L.shape == NodeLayout::Shape::Note) return QPointF(0, 0);
    const auto firstExecIn = std::find_if(L.in.begin(), L.in.end(), [](const PinSlot& s) { return s.exec; });
    const auto firstExecOut = std::find_if(L.out.begin(), L.out.end(), [](const PinSlot& s) { return s.exec; });
    if (firstExecIn != L.in.end()) return firstExecIn->pos;
    if (firstExecOut != L.out.end()) return firstExecOut->pos;
    if (!L.in.empty()) return L.in.front().pos;
    if (!L.out.empty()) return L.out.front().pos;
    return QPointF(0, 0);
}

QPointF snapTopLeft(const NodeLayout& L, QPointF topLeft, double grid) {
    const QPointF a = anchorOffset(L);
    const double x = std::round(topLeft.x() / grid) * grid;
    const double y = std::round((topLeft.y() + a.y()) / grid) * grid - a.y();
    return QPointF(x, y);
}

// ---- geometry -------------------------------------------------------------------------------------------------------------------------

GraphNodeGeometry::GraphNodeGeometry(RGraphModel& model) : AbstractNodeGeometry(model), model_(model) {}

QSize GraphNodeGeometry::size(NodeId id) const {
    const QSizeF s = layoutNode(model_, id).size;
    return QSize(static_cast<int>(std::ceil(s.width())), static_cast<int>(std::ceil(s.height())));
}

QRectF GraphNodeGeometry::boundingRect(NodeId id) const {
    return QRectF(QPointF(0, 0), QSizeF(size(id))).adjusted(-14, -14, 14, 14);   // shadow, latent clock and error badge
}

void GraphNodeGeometry::recomputeSize(NodeId id) const { _graphModel.setNodeData(id, NodeRole::Size, size(id)); }

QPointF GraphNodeGeometry::portPosition(NodeId id, PortType type, PortIndex index) const {
    const NodeLayout L = layoutNode(model_, id);
    const auto& v = type == PortType::In ? L.in : L.out;
    return index < v.size() ? v[index].pos : QPointF();
}

QPointF GraphNodeGeometry::portTextPosition(NodeId id, PortType type, PortIndex index) const {
    const NodeLayout L = layoutNode(model_, id);
    const auto& v = type == PortType::In ? L.in : L.out;
    return index < v.size() ? v[index].labelPos : QPointF();
}

QPointF GraphNodeGeometry::captionPosition(NodeId id) const { return layoutNode(model_, id).titlePos; }

QRectF GraphNodeGeometry::captionRect(NodeId id) const {
    const NodeLayout L = layoutNode(model_, id);
    return QRectF(0, 0, L.size.width(), L.headerH);
}

QPointF GraphNodeGeometry::labelPosition(NodeId) const { return {}; }
QRectF GraphNodeGeometry::labelRect(NodeId) const { return {}; }
QPointF GraphNodeGeometry::widgetPosition(NodeId) const { return {}; }
QRect GraphNodeGeometry::resizeHandleRect(NodeId id) const {
    const NodeLayout L = layoutNode(model_, id);
    if (L.shape != NodeLayout::Shape::Note) return {};
    return QRect(int(L.size.width()) - 16, int(L.size.height()) - 16, 16, 16);
}

void GraphNodeGeometry::resizeBy(NodeId id, QPointF delta) const { model_.resizeBox(id, delta); }

PortIndex GraphNodeGeometry::checkPortHit(NodeId id, PortType type, QPointF p) const {
    const NodeLayout L = layoutNode(model_, id);
    const auto& v = type == PortType::In ? L.in : L.out;
    if (L.shape == NodeLayout::Shape::Knot) {   // left half takes the incoming wire, right half starts a new one
        const bool inside = QRectF(QPointF(-4, -4), L.size + QSizeF(8, 8)).contains(p);
        const bool left = p.x() < L.size.width() / 2.0;
        return inside && !v.empty() && left == (type == PortType::In) ? 0 : InvalidPortIndex;
    }
    // the pin circle (12 units around it), or anywhere on the pin's row: its label and its value box (Unreal: the whole pin is the target)
    const Metrics& m = metrics();
    for (const PinSlot& s : v) {
        const double half = look::kRow / 2.0;
        double x0 = 0, x1 = 0;
        const double lw = (s.showLabel && !s.label.isEmpty()) ? m.pin.horizontalAdvance(s.label) : 0.0;
        if (type == PortType::In) {
            x0 = s.pos.x() - 12.0;
            x1 = std::max(s.labelPos.x() + lw, s.valueBox.isNull() ? 0.0 : s.valueBox.right()) + 4.0;
            x1 = std::max(x1, s.pos.x() + 12.0);
        } else {
            x0 = std::min(s.labelPos.x(), s.pos.x() - 12.0) - 4.0;
            x1 = s.pos.x() + 12.0;
        }
        if (p.y() >= s.pos.y() - half && p.y() < s.pos.y() + half && p.x() >= x0 && p.x() <= x1) return static_cast<PortIndex>(s.index);
    }
    PortIndex best = InvalidPortIndex;
    double bestD = 12.0;   // grab radius around a pin
    for (const PinSlot& s : v) {
        const QPointF d = s.pos - p;
        const double dist = std::sqrt(QPointF::dotProduct(d, d));
        if (dist < bestD) { bestD = dist; best = static_cast<PortIndex>(s.index); }
    }
    return best;
}

} // namespace native::graph
