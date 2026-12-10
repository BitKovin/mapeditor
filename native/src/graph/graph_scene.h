// graph/graph_scene -- the QtNodes scene with the editor's right-click menu: a searchable node palette at the cursor.
// Thread: UI thread only.
#pragma once

#include <QtNodes/internal/BasicGraphicsScene.hpp>

#include <rgraph/rgraph.h>

#include <functional>

namespace native::graph {

class RGraphModel;

class GraphScene : public QtNodes::BasicGraphicsScene {
    Q_OBJECT
public:
    GraphScene(RGraphModel& model, QObject* parent = nullptr);
    /// Supplies the palette for the context menu (it changes with the variables and the loaded API).
    std::function<std::vector<rgraph::PaletteEntry>()> paletteSource;
    /// What a pick in the menu does (the panel wires entity calls to their entity); addEntry when unset.
    std::function<void(const rgraph::PaletteEntry&, QPointF)> onChosen;
    /// Category opened when the menu shows (the selected entity's section), "" for none.
    std::function<QString()> openCategory;
    QMenu* createSceneMenu(QPointF scenePos) override;
    /// A right-click on a node: over one of its pins the panel's pin menu (break links, promote to variable, reset), else the standard node menu.
    QMenu* createStdMenu(QPointF scenePos) override;
    std::function<QMenu*(QtNodes::NodeId, QtNodes::PortType, QtNodes::PortIndex)> pinMenu;
    /// Adds the panel's own entries (add or remove a pin ...) to the menu of the node under the cursor.
    std::function<void(QMenu*, QtNodes::NodeId)> extendNodeMenu;
    QtNodes::NodeId addEntry(const rgraph::PaletteEntry& e, QPointF scenePos);

private:
    RGraphModel& model_;
};

} // namespace native::graph
