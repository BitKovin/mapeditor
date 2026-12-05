#include "graph/graph_connection_painter.h"

#include "graph/graph_node_painter.h"

#include <QtNodes/internal/AbstractGraphModel.hpp>
#include <QtNodes/internal/ConnectionGraphicsObject.hpp>
#include <QtNodes/internal/ConnectionState.hpp>
#include <QtNodes/internal/NodeData.hpp>

#include <QPainter>
#include <QPainterPath>

using namespace QtNodes;

namespace native::graph {

void GraphConnectionPainter::paint(QPainter* painter, ConnectionGraphicsObject const& cgo) const {
    const ConnectionState& state = cgo.connectionState();
    if (state.requiresPort() || state.frozen()) {   // the wire being dragged: the library's dashed line
        DefaultConnectionPainter::paint(painter, cgo);
        return;
    }
    const ConnectionId cid = cgo.connectionId();
    const QString type = cgo.graphModel().portData(cid.outNodeId, PortType::Out, cid.outPortIndex, PortRole::DataType).value<NodeDataType>().id;
    const bool exec = type == QLatin1String("exec");
    const QColor base = exec ? QColor(250, 250, 250) : GraphNodePainter::typeColor(type);
    const bool selected = cgo.isSelected();
    const bool hovered = state.hovered();

    QPainterPath path(cgo.endPoint(PortType::Out));
    const auto c = cgo.pointsC1C2();
    path.cubicTo(c.first, c.second, cgo.endPoint(PortType::In));

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setBrush(Qt::NoBrush);
    const double w = exec ? 2.0 : 1.5;
    QPen pen(selected || hovered ? base.lighter(145) : base, selected ? w + 0.8 : w);
    pen.setCapStyle(Qt::FlatCap);
    painter->setPen(pen);
    painter->drawPath(path);
    painter->restore();
}

} // namespace native::graph
