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

void GraphNodePainter::paint(QPainter* painter, NodeGraphicsObject& ngo) const {
    drawNodeRect(painter, ngo);
    drawPins(painter, ngo);
    drawNodeCaption(painter, ngo);
    drawEntryLabels(painter, ngo);
    drawProcessingIndicator(painter, ngo);
    drawResizeRect(painter, ngo);
    drawNodeLabel(painter, ngo);
    drawValidationIcon(painter, ngo);
    drawProgressValue(painter, ngo);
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
