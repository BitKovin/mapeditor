#include "graph/graph_scene.h"

#include "graph/graph_connection_painter.h"
#include "graph/graph_layout.h"
#include "graph/graph_node_painter.h"
#include "graph/palette_widget.h"
#include "graph/rgraph_model.h"

#include <QtNodes/internal/UndoCommands.hpp>
#include <QtNodes/internal/NodeGraphicsObject.hpp>

#include <QMenu>
#include <QWidgetAction>

namespace native::graph {

GraphScene::GraphScene(RGraphModel& model, QObject* parent) : QtNodes::BasicGraphicsScene(model, parent), model_(model) {
    setNodePainter(std::make_unique<GraphNodePainter>());
    setConnectionPainter(std::make_unique<GraphConnectionPainter>());
    setNodeGeometry(std::make_unique<GraphNodeGeometry>(model));
    dragHint = [this](QtNodes::ConnectionId const& c) { return model_.whyNot(c); };
    pinTip = [this](QtNodes::NodeId n, QtNodes::PortType t, QtNodes::PortIndex i) { return model_.pinTip(n, t, i); };
    onModelReset();   // the base constructor built the node items with the default geometry
}

QtNodes::NodeId GraphScene::addEntry(const rgraph::PaletteEntry& e, QPointF scenePos) {
    // through the scene's undo stack: Ctrl+Z removes the node again
    undoStack().push(new QtNodes::CreateCommand(this, RGraphModel::encodeEntry(e), scenePos));
    return QtNodes::InvalidNodeId;
}

QMenu* GraphScene::createSceneMenu(QPointF scenePos) {
    auto* menu = new QMenu();
    auto* action = new QWidgetAction(menu);
    auto* palette = new PaletteWidget(menu);
    palette->setMinimumSize(280, 340);
    if (paletteSource) palette->setEntries(paletteSource(), openCategory ? openCategory() : QString());
    action->setDefaultWidget(palette);
    menu->addAction(action);
    connect(palette, &PaletteWidget::chosen, this, [this, menu, scenePos](const rgraph::PaletteEntry& e) {
        menu->close();
        if (onChosen) onChosen(e, scenePos);
        else addEntry(e, scenePos);
    });
    palette->focusSearch();
    if (extendSceneMenu) extendSceneMenu(menu);
    return menu;
}

QPointF GraphScene::snapNodePosition(QtNodes::NodeId nodeId, QPointF desiredTopLeft, Qt::KeyboardModifiers mods) const {
    if (!snapEnabled || (mods & Qt::AltModifier)) return desiredTopLeft;
    return snapTopLeft(layoutNode(model_, nodeId), desiredTopLeft);
}

QMenu* GraphScene::createStdMenu(QPointF scenePos) {
    if (pinMenu) {
        for (QGraphicsItem* item : items(scenePos)) {
            auto* ngo = qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(item);
            if (!ngo) continue;
            const QPointF local = scenePos - model_.nodeData(ngo->nodeId(), QtNodes::NodeRole::Position).toPointF();
            for (QtNodes::PortType t : {QtNodes::PortType::In, QtNodes::PortType::Out}) {
                const QtNodes::PortIndex i = nodeGeometry().checkPortHit(ngo->nodeId(), t, local);
                if (i == QtNodes::InvalidPortIndex) continue;
                if (QMenu* m = pinMenu(ngo->nodeId(), t, i)) return m;
            }
            break;
        }
    }
    QMenu* menu = QtNodes::BasicGraphicsScene::createStdMenu(scenePos);
    if (extendNodeMenu) {
        for (QGraphicsItem* item : items(scenePos))
            if (auto* ngo = qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(item)) { extendNodeMenu(menu, ngo->nodeId()); break; }
    }
    return menu;
}

} // namespace native::graph
