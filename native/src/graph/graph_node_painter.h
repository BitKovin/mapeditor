// graph/graph_node_painter -- node look of the graph editor: execution pins are white arrows, data pins are circles coloured by their type.
// Thread: UI thread only.
#pragma once

#include <QtNodes/internal/DefaultNodePainter.hpp>

namespace native::graph {

class GraphNodePainter : public QtNodes::DefaultNodePainter {
public:
    void paint(QPainter* painter, QtNodes::NodeGraphicsObject& ngo) const override;
    /// The colour of a data pin or wire of this rscript type.
    static QColor typeColor(const QString& type);

private:
    void drawPins(QPainter* painter, QtNodes::NodeGraphicsObject& ngo) const;
};

} // namespace native::graph
