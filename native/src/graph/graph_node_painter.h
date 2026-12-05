// graph/graph_node_painter -- node look of the graph editor, after the "Flat Nodes" style for Unreal Blueprints: a flat dark body, a solid header by node
// kind (events red, actions blue, pure functions green, flow grey), white arrow execution pins, round data pins coloured by type (hollow while unwired),
// constants of unwired inputs in small boxes, a clock on latent nodes. Positions come from graph_layout, the same source the geometry uses.
// Thread: UI thread only.
#pragma once

#include <QtNodes/internal/AbstractNodePainter.hpp>

class QPainter;

namespace native::graph {

struct NodeLayout;

class GraphNodePainter : public QtNodes::AbstractNodePainter {
public:
    void paint(QPainter* painter, QtNodes::NodeGraphicsObject& ngo) const override;

private:
    void drawBody(QPainter* p, QtNodes::NodeGraphicsObject& ngo, const NodeLayout& L) const;
    void drawHeader(QPainter* p, const NodeLayout& L) const;
    void drawPins(QPainter* p, QtNodes::NodeGraphicsObject& ngo, const NodeLayout& L) const;
    void drawBadges(QPainter* p, QtNodes::NodeGraphicsObject& ngo, const NodeLayout& L) const;
};

} // namespace native::graph
