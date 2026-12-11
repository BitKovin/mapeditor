#include "graph/graph_node_painter.h"

#include "graph/graph_layout.h"
#include "graph/rgraph_model.h"

#include <QtNodes/internal/AbstractGraphModel.hpp>
#include <QtNodes/internal/BasicGraphicsScene.hpp>
#include <QtNodes/internal/ConnectionGraphicsObject.hpp>
#include <QtNodes/internal/ConnectionIdUtils.hpp>
#include <QtNodes/internal/ConnectionState.hpp>
#include <QtNodes/internal/NodeData.hpp>
#include <QtNodes/internal/NodeGraphicsObject.hpp>
#include <QtNodes/internal/NodeState.hpp>

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>

#include <cmath>

using namespace QtNodes;

namespace native::graph {

namespace {

QColor mix(const QColor& a, const QColor& b, double t) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t, a.blueF() + (b.blueF() - a.blueF()) * t);
}

void drawShadow(QPainter* p, const QRectF& box) {
    p->save();
    p->setPen(Qt::NoPen);
    for (int s = 5; s >= 1; --s) {   // a few translucent layers: dark close to the node, fading out, offset downwards
        p->setBrush(QColor(0, 0, 0, 14 + (5 - s) * 6));
        p->drawRoundedRect(box.translated(0, 2.5).adjusted(-s * 0.6, -s * 0.3, s * 0.6, s), 2 + s * 0.6, 2 + s * 0.6);
    }
    p->restore();
}

void drawExecPin(QPainter* p, QPointF c, bool filled) {
    QPainterPath tri;
    tri.moveTo(c.x() - 4.0, c.y() - 5.5);
    tri.lineTo(c.x() + 4.5, c.y());
    tri.lineTo(c.x() - 4.0, c.y() + 5.5);
    tri.closeSubpath();
    const QColor w(240, 240, 240);
    p->setPen(QPen(w, 1.3, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    p->setBrush(filled ? QBrush(w) : QBrush(Qt::NoBrush));
    p->drawPath(tri);
}

void drawDataPin(QPainter* p, QPointF c, const QColor& col, bool filled) {
    const double r = look::kPinR;
    QPainterPath nub;   // the small arrow on the right of every data pin
    nub.moveTo(c.x() + r - 0.6, c.y() - 2.6);
    nub.lineTo(c.x() + r + 2.6, c.y());
    nub.lineTo(c.x() + r - 0.6, c.y() + 2.6);
    nub.closeSubpath();
    p->setPen(Qt::NoPen);
    p->setBrush(col);
    p->drawPath(nub);
    if (filled) {
        p->drawEllipse(c, r, r);
    } else {
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(col, 1.5));
        p->drawEllipse(c, r - 0.75, r - 0.75);
    }
}

void drawCheckBox(QPainter* p, const QRectF& r, bool checked) {
    p->setPen(QPen(QColor(150, 151, 155), 1.0));
    p->setBrush(QColor(22, 23, 25));
    p->drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
    if (!checked) return;
    QPainterPath tick;
    tick.moveTo(r.left() + 2.8, r.center().y() + 0.2);
    tick.lineTo(r.left() + 5.0, r.bottom() - 3.0);
    tick.lineTo(r.right() - 2.5, r.top() + 3.0);
    p->setPen(QPen(QColor(235, 235, 235), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->setBrush(Qt::NoBrush);
    p->drawPath(tick);
}

void drawValueBox(QPainter* p, const QRectF& r, const QString& text) {
    p->setPen(QPen(QColor(150, 151, 155), 1.0));
    p->setBrush(QColor(22, 23, 25));
    p->drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
    p->setFont(look::valueFont());
    p->setPen(QColor(205, 206, 210));
    const QFontMetricsF fm(look::valueFont());
    const QString shown = fm.elidedText(text, Qt::ElideRight, r.width() - 9.0);
    p->drawText(QPointF(r.left() + 5.0, std::round(r.center().y() + fm.capHeight() / 2.0)), shown);
}

} // namespace

void GraphNodePainter::paint(QPainter* painter, NodeGraphicsObject& ngo) const {
    auto* model = dynamic_cast<RGraphModel*>(&ngo.graphModel());
    if (!model) return;
    const NodeLayout L = layoutNode(*model, ngo.nodeId());
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);
    drawBody(painter, ngo, L);
    drawHeader(painter, L);
    drawPins(painter, ngo, L);
    if (!L.addRow.isNull()) {   // "+ Add pin": a click adds one
        painter->setPen(QPen(QColor(255, 255, 255, 60), 1.0, Qt::DashLine));
        painter->setBrush(QColor(255, 255, 255, 14));
        painter->drawRoundedRect(L.addRow, 4, 4);
        painter->setFont(look::pinFont());
        painter->setPen(look::text());
        painter->drawText(L.addRow, Qt::AlignCenter, L.addLabel);
    }
    drawBadges(painter, ngo, L);
    painter->restore();
}

void GraphNodePainter::drawBody(QPainter* p, NodeGraphicsObject& ngo, const NodeLayout& L) const {
    const QRectF box(QPointF(0, 0), L.size);
    const double r = 1.5;   // hard edges
    if (L.shape == NodeLayout::Shape::Knot) {
        const QRectF pill = box.adjusted(0.5, 0.5, -0.5, -0.5);
        p->setPen(QPen(ngo.isSelected() ? look::accent() : QColor(L.header.red(), L.header.green(), L.header.blue(), 150), ngo.isSelected() ? 1.5 : 1.0));
        p->setBrush(look::body());
        p->drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
        p->setPen(Qt::NoPen);
        p->setBrush(L.header);
        p->drawEllipse(box.center(), 3.5, 3.5);
        return;
    }
    if (L.shape != NodeLayout::Shape::Note) drawShadow(p, box);
    p->setPen(Qt::NoPen);
    if (L.shape == NodeLayout::Shape::Note) {   // comment box: tinted backdrop, solid title bar, grip in the corner
        const QColor c = L.header;
        p->setBrush(QColor(c.red(), c.green(), c.blue(), 46));
        p->drawRoundedRect(box, r, r);
        p->setBrush(QColor(c.red(), c.green(), c.blue(), 215));
        p->drawRoundedRect(QRectF(0, 0, box.width(), L.headerH), r, r);
        p->setPen(QPen(QColor(c.red(), c.green(), c.blue(), 140), 1));
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), r, r);
        p->setPen(QPen(QColor(200, 200, 205, 150), 1));
        for (int i = 0; i < 3; ++i) {
            const double o = 4 + i * 4;
            p->drawLine(QPointF(box.width() - 2, box.height() - o), QPointF(box.width() - o, box.height() - 2));
        }
        p->setPen(Qt::NoPen);
    } else {
        p->setBrush(look::body());
        p->drawRoundedRect(box, r, r);
        QPainterPath clip;
        clip.addRoundedRect(box, r, r);
        p->save();
        p->setClipPath(clip);
        p->setBrush(L.header);
        if (L.shape == NodeLayout::Shape::Full) p->drawRect(QRectF(0, 0, box.width(), L.headerH));
        if (L.shape == NodeLayout::Shape::Variable) p->drawRect(QRectF(0, 0, box.width(), look::kBar));
        p->restore();
    }
    // frame: selection in the editor's accent, errors red, warnings amber; otherwise none (the shadow separates the node)
    QColor frame;
    const QVariant v = ngo.graphModel().nodeData(ngo.nodeId(), NodeRole::ValidationState);
    if (v.canConvert<NodeValidationState>()) {
        const auto st = v.value<NodeValidationState>();
        if (st._state == NodeValidationState::State::Error) frame = QColor(229, 72, 64);
        else if (st._state == NodeValidationState::State::Warning) frame = QColor(240, 160, 48);
    }
    if (ngo.isSelected()) frame = look::accent();
    if (frame.isValid()) {
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(frame, 1.5));
        p->drawRoundedRect(box.adjusted(-1.25, -1.25, 1.25, 1.25), r + 1, r + 1);
    }
}

void GraphNodePainter::drawHeader(QPainter* p, const NodeLayout& L) const {
    if (L.shape == NodeLayout::Shape::Knot) return;
    if (L.shape == NodeLayout::Shape::Compact) {
        QFont f = look::symbolFont();
        if (L.symbol.size() > 2) f.setPixelSize(15);   // words (AND, OR, NOT) smaller than symbols
        p->setFont(f);
        p->setPen(QColor(168, 170, 176));
        double x = L.symbolPos.x();
        if (L.symbol.size() > 2) x += (QFontMetricsF(look::symbolFont()).horizontalAdvance(L.symbol) - QFontMetricsF(f).horizontalAdvance(L.symbol)) / 2.0;
        p->drawText(QPointF(x, L.symbolPos.y() - (L.symbol.size() > 2 ? 1.0 : 0.0)), L.symbol);
        return;
    }
    if (L.shape == NodeLayout::Shape::Variable && L.title.isEmpty()) return;   // getters: the label is the output's
    // icon
    const double cy = L.subtitle.isEmpty() ? L.headerH / 2.0 : 12.0;
    if (L.icon == NodeLayout::Icon::Event) {
        QPainterPath d;   // a diamond with an arrow inside: "this starts here"
        const double cx = 15.0, s = 6.0;
        d.moveTo(cx, cy - s); d.lineTo(cx + s, cy); d.lineTo(cx, cy + s); d.lineTo(cx - s, cy); d.closeSubpath();
        p->setPen(QPen(QColor(240, 240, 240), 1.6, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
        p->setBrush(Qt::NoBrush);
        p->drawPath(d);
        QPainterPath a;
        a.moveTo(cx - 1.5, cy - 2.6); a.lineTo(cx + 2.4, cy); a.lineTo(cx - 1.5, cy + 2.6); a.closeSubpath();
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(240, 240, 240));
        p->drawPath(a);
    } else if (L.icon == NodeLayout::Icon::Function) {
        QFont f(QStringLiteral("Times New Roman"));
        f.setPixelSize(16);
        f.setItalic(true);
        f.setBold(true);
        p->setFont(f);
        p->setPen(mix(L.header, QColor(255, 255, 255), 0.62));
        p->drawText(QPointF(10.0, std::round(cy + 5.0)), QStringLiteral("f"));
    }
    p->setFont(look::titleFont());
    p->setPen(L.shape == NodeLayout::Shape::Variable ? QColor(196, 197, 201) : look::titleText());
    p->drawText(L.titlePos, L.title);
    if (!L.subtitle.isEmpty()) {
        p->setFont(look::subtitleFont());
        p->setPen(mix(L.header, QColor(255, 255, 255), 0.55));
        p->drawText(L.subtitlePos, L.subtitle);
    }
}

void GraphNodePainter::drawPins(QPainter* p, NodeGraphicsObject& ngo, const NodeLayout& L) const {
    AbstractGraphModel& model = ngo.graphModel();
    const NodeId id = ngo.nodeId();
    const ConnectionGraphicsObject* reacting = ngo.nodeState().connectionForReaction();
    p->setFont(look::pinFont());
    for (PortType type : {PortType::In, PortType::Out}) {
        for (const PinSlot& s : type == PortType::In ? L.in : L.out) {
            const bool connected = !model.connections(id, type, static_cast<PortIndex>(s.index)).empty();
            // while a wire is dragged, the pins it cannot end on fade (Unreal): only the ones that fit stay bright
            const ConnectionGraphicsObject* draft = ngo.nodeScene() ? ngo.nodeScene()->draftConnection() : nullptr;
            const bool dim = draft && draft->connectionState().requiredPort() == type
                && !model.connectionPossible(makeCompleteConnectionId(draft->connectionId(), id, static_cast<PortIndex>(s.index)));
            p->setOpacity(dim ? 0.28 : 1.0);
            // while a wire is dragged, pins it may connect to get a soft halo
            if (reacting && reacting->connectionState().requiredPort() == type) {
                const ConnectionId cid = makeCompleteConnectionId(reacting->connectionId(), id, static_cast<PortIndex>(s.index));
                if (model.connectionPossible(cid)) {
                    p->setPen(Qt::NoPen);
                    p->setBrush(QColor(255, 255, 255, 46));
                    p->drawEllipse(s.pos, 8.5, 8.5);
                }
            }
            if (L.shape != NodeLayout::Shape::Knot) {
                if (s.exec) drawExecPin(p, s.pos, connected);
                else drawDataPin(p, s.pos, look::typeColor(s.type), connected);
            }
            if (s.showLabel && !s.label.isEmpty()) {
                p->setFont(look::pinFont());
                p->setPen(look::text());
                p->drawText(s.labelPos, s.label);
            }
            const bool showValue = !s.valueBox.isNull() && (s.editable || !s.value.isEmpty()) && (type == PortType::Out || !connected);
            if (showValue) {
                if (s.boolValue) drawCheckBox(p, s.valueBox, s.value == QLatin1String("true") || s.value == QLatin1String("1"));
                else drawValueBox(p, s.valueBox, s.value);
            }
            p->setOpacity(1.0);
        }
    }
    if (reacting) ngo.nodeState().resetConnectionForReaction();
}

void GraphNodePainter::drawBadges(QPainter* p, NodeGraphicsObject& ngo, const NodeLayout& L) const {
    double x = L.size.width() - 3.0;
    if (L.latent) {   // a clock on the top right corner: this node waits
        const QPointF c(x, 2.0);
        p->setPen(QPen(QColor(20, 20, 22), 1.0));
        p->setBrush(QColor(246, 246, 246));
        p->drawEllipse(c, 8.0, 8.0);
        p->setPen(QPen(QColor(24, 24, 26), 1.6, Qt::SolidLine, Qt::RoundCap));
        p->drawLine(c, c + QPointF(0, -5.0));
        p->drawLine(c, c + QPointF(3.6, 0));
        x -= 20.0;
    }
    const QVariant v = ngo.graphModel().nodeData(ngo.nodeId(), NodeRole::ValidationState);
    if (!v.canConvert<NodeValidationState>()) return;
    const auto st = v.value<NodeValidationState>();
    if (st._state == NodeValidationState::State::Valid) return;
    const QPointF c(x, 2.0);
    p->setPen(QPen(QColor(20, 20, 22), 1.0));
    p->setBrush(st._state == NodeValidationState::State::Error ? QColor(229, 72, 64) : QColor(240, 160, 48));
    p->drawEllipse(c, 8.0, 8.0);
    QFont f = look::titleFont();
    f.setWeight(QFont::Black);
    p->setFont(f);
    p->setPen(QColor(255, 255, 255));
    p->drawText(QRectF(c.x() - 8, c.y() - 8, 16, 16), Qt::AlignCenter, QStringLiteral("!"));
}

} // namespace native::graph
