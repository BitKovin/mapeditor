// graph/graph_layout -- where everything of a node sits: size, header, pin rows, labels and value boxes. One function computes it; the node geometry
// (what QtNodes uses for wires and hit tests) and the painter both read it, so a pin is always drawn exactly where its wire ends.
// The look follows the "Flat Nodes" style for Unreal Blueprints: flat dark body, solid header, 26 px pin rows, pins inset from the edge.
// Thread: UI thread only.
#pragma once

#include <QtNodes/internal/AbstractNodeGeometry.hpp>

#include <QColor>
#include <QFont>
#include <QPointF>
#include <QRectF>
#include <QString>

#include <vector>

namespace native::graph {

class RGraphModel;

namespace look {
// metrics, in scene units at 100 % zoom
constexpr double kHeader = 24.0;      // one-line header
constexpr double kHeader2 = 38.0;     // header with a subtitle line
constexpr double kRow = 26.0;         // pin row pitch
constexpr double kGrid = kRow / 2.0;  // the canvas grid a node snaps to (13)
constexpr double kRowsTop = 3.0;      // gap between header and the first row
constexpr double kRowsBottom = 5.0;   // gap below the last row
constexpr double kPinInset = 16.0;    // pin centre from the node edge
constexpr double kLabelGap = 12.0;    // pin centre to label
constexpr double kBar = 4.0;          // the coloured top line of variable nodes
constexpr double kPinR = 4.5;         // data pin radius

QFont titleFont();
QFont subtitleFont();
QFont pinFont();
QFont valueFont();
QFont symbolFont();

QColor canvas();
QColor body();
QColor text();         // pin labels
QColor titleText();
QColor accent();       // selection (the editor's accent)
QColor typeColor(const QString& type);   // data pins and wires
} // namespace look

struct PinSlot {
    int index = 0;
    QString name, type;
    bool exec = false;
    QPointF pos;            // pin centre = wire end, node coordinates
    bool showLabel = true;
    QString label;
    QPointF labelPos;       // baseline start
    QString value;          // constant of an unwired input ("" = none)
    bool boolValue = false; // value drawn as a check box
    QRectF valueBox;
    bool editable = false;  // an unwired input of a basic type: its constant is edited on the node itself
};

struct NodeLayout {
    enum class Shape { Full, Variable, Compact, Knot, Note } shape = Shape::Full;
    enum class Icon { None, Event, Function } icon = Icon::None;
    QSizeF size;
    double headerH = 0;     // coloured header height (Full, Note) or bar + title area (Variable)
    QColor header;          // header or bar colour
    QString title, subtitle, symbol;
    QPointF titlePos, subtitlePos, symbolPos;   // baselines
    bool latent = false;
    std::vector<PinSlot> in, out;
    QRectF addRow;          // a "+ Add pin" row under the pins of Sequence, Switch and Parallel (null for other nodes)
    QString addLabel;
};

NodeLayout layoutNode(const RGraphModel& model, QtNodes::NodeId id);

/// The point of a node that snaps to the grid, in node coordinates: the first Exec input pin, else the first Exec output,
/// else the first input pin, else the first output pin; for a Note (comment box) and a node without pins: (0, 0).
QPointF anchorOffset(const NodeLayout& layout);
/// Snapped top-left for a node whose layout is `layout` and whose top-left would be `topLeft`:
/// x = round(topLeft.x / grid) * grid;  y = round((topLeft.y + a.y) / grid) * grid - a.y   (a = anchorOffset)
QPointF snapTopLeft(const NodeLayout& layout, QPointF topLeft, double grid = look::kGrid);

// QtNodes geometry backed by layoutNode.
class GraphNodeGeometry : public QtNodes::AbstractNodeGeometry {
public:
    explicit GraphNodeGeometry(RGraphModel& model);
    QRectF boundingRect(QtNodes::NodeId id) const override;
    QSize size(QtNodes::NodeId id) const override;
    void recomputeSize(QtNodes::NodeId id) const override;
    QPointF portPosition(QtNodes::NodeId id, QtNodes::PortType type, QtNodes::PortIndex index) const override;
    QPointF portTextPosition(QtNodes::NodeId id, QtNodes::PortType type, QtNodes::PortIndex index) const override;
    QPointF captionPosition(QtNodes::NodeId id) const override;
    QRectF captionRect(QtNodes::NodeId id) const override;
    QPointF labelPosition(QtNodes::NodeId id) const override;
    QRectF labelRect(QtNodes::NodeId id) const override;
    QPointF widgetPosition(QtNodes::NodeId id) const override;
    QtNodes::PortIndex checkPortHit(QtNodes::NodeId id, QtNodes::PortType type, QPointF nodePoint) const override;
    QRect resizeHandleRect(QtNodes::NodeId id) const override;
    void resizeBy(QtNodes::NodeId id, QPointF delta) const override;
    int getPortSpacing() override { return static_cast<int>(look::kRow); }

private:
    RGraphModel& model_;
};

} // namespace native::graph
