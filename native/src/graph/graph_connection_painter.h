// graph/graph_connection_painter -- wires in the Blueprint look: execution wires are thick and white, data wires take the colour of their pin type
// (the same colours as the pins, GraphNodePainter::typeColor).
// Thread: UI thread only.
#pragma once

#include <QtNodes/internal/DefaultConnectionPainter.hpp>

namespace native::graph {

class GraphConnectionPainter : public QtNodes::DefaultConnectionPainter {
public:
    void paint(QPainter* painter, QtNodes::ConnectionGraphicsObject const& cgo) const override;
};

} // namespace native::graph
