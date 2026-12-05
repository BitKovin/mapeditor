// graph/graph_node_painter -- node look of the graph editor, after Unreal's Blueprints: a dark body with a coloured header bar by node kind, execution pins
// are white arrows, data pins are circles coloured by their type (hollow while unwired, filled once wired).
// Thread: UI thread only.
#pragma once

#include <QtNodes/internal/DefaultNodePainter.hpp>

namespace native::graph {

class GraphNodePainter : public QtNodes::DefaultNodePainter {
public:
    void paint(QPainter* painter, QtNodes::NodeGraphicsObject& ngo) const override;
    /// The colour of a data pin or wire of this rscript type.
    static QColor typeColor(const QString& type);
    /// The colour of the header bar of a node of this kind (events red, functions green, flow grey, ...).
    static QColor headerColor(const QString& kind);

private:
    void drawBody(QPainter* painter, QtNodes::NodeGraphicsObject& ngo) const;
    void drawTitle(QPainter* painter, QtNodes::NodeGraphicsObject& ngo) const;
    void drawPins(QPainter* painter, QtNodes::NodeGraphicsObject& ngo) const;
};

} // namespace native::graph
