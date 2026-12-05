#include "graph/graph_node_painter.h"

#include <QtNodes/internal/AbstractGraphModel.hpp>
#include <QtNodes/internal/AbstractNodeGeometry.hpp>
#include <QtNodes/internal/BasicGraphicsScene.hpp>
#include <QtNodes/internal/NodeData.hpp>
#include <QtNodes/internal/NodeGraphicsObject.hpp>
#include <QtNodes/internal/NodeStyle.hpp>

#include <QPainter>
#include <QPainterPath>

using namespace QtNodes;

namespace native::graph {

QColor GraphNodePainter::typeColor(const QString& type) {
    if (type == QLatin1String("bool")) return QColor(220, 70, 70);
    if (type.startsWith(QLatin1String("int")) || type.startsWith(QLatin1String("uint"))) return QColor(60, 200, 190);
    if (type == QLatin1String("float") || type == QLatin1String("double")) return QColor(110, 210, 70);
    if (type == QLatin1String("string")) return QColor(220, 90, 200);
    if (type.startsWith(QLatin1String("Entity"))) return QColor(240, 150, 40);
    if (type.startsWith(QLatin1String("vec")) || type.startsWith(QLatin1String("quat")) || type.startsWith(QLatin1String("mat"))) return QColor(240, 210, 60);
    return QColor::fromHsv(static_cast<int>(qHash(type) % 360), 120, 220);   // other types: a stable colour per name
}

QColor GraphNodePainter::headerColor(const QString& kind) {
    if (kind.startsWith(QLatin1String("event.subscribe")) || kind.startsWith(QLatin1String("event.wait"))) return QColor(20, 110, 125);
    if (kind.startsWith(QLatin1String("event."))) return QColor(165, 28, 28);
    if (kind == QLatin1String("flow.call") || kind == QLatin1String("flow.return")) return QColor(35, 90, 160);
    if (kind.startsWith(QLatin1String("flow."))) return QColor(98, 98, 104);
    if (kind.startsWith(QLatin1String("var."))) return QColor(45, 70, 105);
    if (kind.startsWith(QLatin1String("lit.")) || kind.startsWith(QLatin1String("math."))) return QColor(62, 110, 66);
    if (kind == QLatin1String("entity.ref")) return QColor(165, 100, 20);
    if (kind == QLatin1String("util.comment")) return QColor(150, 130, 40);
    if (kind == QLatin1String("util.reroute")) return QColor(70, 70, 76);
    return QColor(68, 120, 62);   // function calls
}

void GraphNodePainter::paint(QPainter* painter, NodeGraphicsObject& ngo) const {
    drawBody(painter, ngo);
    drawPins(painter, ngo);
    drawTitle(painter, ngo);
    drawEntryLabels(painter, ngo);
    drawProcessingIndicator(painter, ngo);
    drawResizeRect(painter, ngo);
    drawNodeLabel(painter, ngo);
    drawValidationIcon(painter, ngo);
    drawProgressValue(painter, ngo);
}

void GraphNodePainter::drawBody(QPainter* painter, NodeGraphicsObject& ngo) const {
    AbstractGraphModel& model = ngo.graphModel();
    const NodeId id = ngo.nodeId();
    AbstractNodeGeometry& geometry = ngo.nodeScene()->nodeGeometry();
    const QSize size = geometry.size(id);
    const QString kind = model.nodeData(id, NodeRole::Type).toString();
    const QRectF box(0, 0, size.width(), size.height());
    const double r = 6.0;
    const double headerH = geometry.captionPosition(id).y() + 7.0;

    QColor outline(6, 6, 8);
    double penW = 1.4;
    const QVariant v = model.nodeData(id, NodeRole::ValidationState);
    if (v.canConvert<NodeValidationState>()) {
        const auto st = v.value<NodeValidationState>();
        if (st._state == NodeValidationState::State::Error) { outline = QColor(235, 70, 60); penW = 2.4; }
        else if (st._state == NodeValidationState::State::Warning) { outline = QColor(240, 180, 40); penW = 2.4; }
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    // soft shadow
    painter->setPen(Qt::NoPen);
    for (int i = 5; i >= 1; --i) {
        painter->setBrush(QColor(0, 0, 0, 16));
        painter->drawRoundedRect(box.adjusted(-i, -i + 3, i, i + 3), r + i, r + i);
    }
    // body
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(26, 26, 29, 242));
    painter->drawRoundedRect(box, r, r);
    // header bar, clipped to the rounded top
    QPainterPath clip;
    clip.addRoundedRect(box, r, r);
    painter->setClipPath(clip);
    const QColor hc = headerColor(kind);
    QLinearGradient g(0, 0, size.width(), 0);
    g.setColorAt(0.0, hc);
    g.setColorAt(1.0, hc.darker(145));
    painter->setBrush(g);
    painter->drawRect(QRectF(0, 0, size.width(), headerH));
    painter->setBrush(QColor(255, 255, 255, 26));   // a faint highlight along the top edge
    painter->drawRect(QRectF(0, 0, size.width(), 2.0));
    painter->setClipping(false);
    // outline; selected nodes get the orange Blueprint frame
    const bool selected = ngo.isSelected();
    if (selected) {
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(QColor(255, 170, 40, 90), 5.0));
        painter->drawRoundedRect(box, r, r);
    }
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(selected ? QColor(255, 175, 45) : outline, selected ? 2.2 : penW));
    painter->drawRoundedRect(box, r, r);
    painter->restore();
}

void GraphNodePainter::drawTitle(QPainter* painter, NodeGraphicsObject& ngo) const {
    AbstractGraphModel& model = ngo.graphModel();
    const NodeId id = ngo.nodeId();
    AbstractNodeGeometry& geometry = ngo.nodeScene()->nodeGeometry();
    const QString kind = model.nodeData(id, NodeRole::Type).toString();
    const QString title = model.nodeData(id, NodeRole::Caption).toString();
    const double baseline = geometry.captionPosition(id).y();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    double x = 10.0;
    // icon: a diamond for events, an italic f for functions
    if (kind.startsWith(QLatin1String("event."))) {
        QPainterPath d;
        const double cy = baseline - 5.0;
        d.moveTo(x + 5, cy - 5); d.lineTo(x + 10, cy); d.lineTo(x + 5, cy + 5); d.lineTo(x, cy); d.closeSubpath();
        painter->setPen(QPen(Qt::white, 1.4));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(d);
        x += 17.0;
    } else if (kind == QLatin1String("call") || kind == QLatin1String("flow.call")) {
        QFont f = painter->font();
        f.setItalic(true);
        f.setBold(true);
        painter->setFont(f);
        painter->setPen(QColor(255, 255, 255, 200));
        painter->drawText(QPointF(x, baseline), QStringLiteral("f"));
        x += 12.0;
    }
    QFont f = painter->font();
    f.setBold(true);
    f.setItalic(false);
    painter->setFont(f);
    painter->setPen(QColor(245, 245, 245));
    painter->drawText(QPointF(x, baseline), title);
    painter->restore();
}

void GraphNodePainter::drawPins(QPainter* painter, NodeGraphicsObject& ngo) const {
    AbstractGraphModel& model = ngo.graphModel();
    const NodeId id = ngo.nodeId();
    AbstractNodeGeometry& geometry = ngo.nodeScene()->nodeGeometry();
    const double d = 6.0;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    for (PortType type : {PortType::Out, PortType::In}) {
        const unsigned n = model.nodeData(id, type == PortType::Out ? NodeRole::OutPortCount : NodeRole::InPortCount).toUInt();
        for (PortIndex i = 0; i < n; ++i) {
            const QPointF p = geometry.portPosition(id, type, i);
            const QString t = model.portData(id, type, i, PortRole::DataType).value<NodeDataType>().id;
            const bool connected = !model.connections(id, type, i).empty();
            if (t == QLatin1String("exec")) {
                QPainterPath tri;
                tri.moveTo(p.x() - d * 0.7, p.y() - d * 0.9);
                tri.lineTo(p.x() + d * 0.9, p.y());
                tri.lineTo(p.x() - d * 0.7, p.y() + d * 0.9);
                tri.closeSubpath();
                painter->setPen(QPen(Qt::white, 1.4));
                painter->setBrush(connected ? QBrush(Qt::white) : QBrush(QColor(30, 30, 30)));
                painter->drawPath(tri);
            } else {
                const QColor c = typeColor(t);
                painter->setPen(QPen(c, 1.6));
                painter->setBrush(connected ? QBrush(c) : QBrush(QColor(30, 30, 30)));
                painter->drawEllipse(p, d * 0.7, d * 0.7);
            }
        }
    }
    painter->restore();
}

} // namespace native::graph
