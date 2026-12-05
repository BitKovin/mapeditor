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
    const double r = 1.5;   // hard edges: a touch of rounding only
    const double headerH = geometry.captionPosition(id).y() + 6.0;

    QColor outline(8, 8, 10);
    double penW = 1.0;
    const QVariant v = model.nodeData(id, NodeRole::ValidationState);
    if (v.canConvert<NodeValidationState>()) {
        const auto st = v.value<NodeValidationState>();
        if (st._state == NodeValidationState::State::Error) { outline = QColor(229, 100, 94); penW = 1.5; }
        else if (st._state == NodeValidationState::State::Warning) { outline = QColor(240, 160, 48); penW = 1.5; }
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(30, 31, 35));                       // body: one flat surface
    painter->drawRoundedRect(box, r, r);
    QPainterPath clip;
    clip.addRoundedRect(box, r, r);
    painter->setClipPath(clip);
    painter->setBrush(headerColor(kind));                         // header: one flat colour
    painter->drawRect(QRectF(0, 0, size.width(), headerH));
    painter->setClipping(false);
    const bool selected = ngo.isSelected();
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(selected ? QColor(0x3b, 0x8e, 0xea) : outline, selected ? 1.6 : penW));   // selection uses the editor's accent colour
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
    double x = 8.0;
    // icon: a diamond for events, an italic f for functions
    if (kind.startsWith(QLatin1String("event."))) {
        QPainterPath d;
        const double cy = baseline - 5.0;
        d.moveTo(x + 5, cy - 5); d.lineTo(x + 10, cy); d.lineTo(x + 5, cy + 5); d.lineTo(x, cy); d.closeSubpath();
        painter->setPen(QPen(Qt::white, 1.4));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(d);
        x += 15.0;
    } else if (kind == QLatin1String("call") || kind == QLatin1String("flow.call")) {
        QFont f = painter->font();
        f.setItalic(true);
        painter->setFont(f);
        painter->setPen(QColor(255, 255, 255, 170));
        painter->drawText(QPointF(x, baseline), QStringLiteral("f"));
        x += 11.0;
    }
    QFont f = painter->font();
    f.setBold(false);
    f.setItalic(false);
    painter->setFont(f);
    painter->setPen(QColor(242, 243, 245));
    painter->drawText(QPointF(x, baseline), title);
    painter->restore();
}

void GraphNodePainter::drawPins(QPainter* painter, NodeGraphicsObject& ngo) const {
    AbstractGraphModel& model = ngo.graphModel();
    const NodeId id = ngo.nodeId();
    AbstractNodeGeometry& geometry = ngo.nodeScene()->nodeGeometry();
    const double d = 4.6;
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
                painter->setPen(QPen(Qt::white, 1.2));
                painter->setBrush(connected ? QBrush(Qt::white) : QBrush(QColor(30, 31, 35)));
                painter->drawPath(tri);
            } else {
                const QColor c = typeColor(t);
                painter->setPen(QPen(c, 1.3));
                painter->setBrush(connected ? QBrush(c) : QBrush(QColor(30, 31, 35)));
                painter->drawEllipse(p, d * 0.75, d * 0.75);
            }
        }
    }
    painter->restore();
}

} // namespace native::graph
