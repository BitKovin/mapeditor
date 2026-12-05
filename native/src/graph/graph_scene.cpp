#include "graph/graph_scene.h"

#include "graph/graph_node_painter.h"
#include "graph/palette_widget.h"
#include "graph/rgraph_model.h"

#include <QMenu>
#include <QWidgetAction>

namespace native::graph {

GraphScene::GraphScene(RGraphModel& model, QObject* parent) : QtNodes::BasicGraphicsScene(model, parent), model_(model) {
    setNodePainter(std::make_unique<GraphNodePainter>());
}

QtNodes::NodeId GraphScene::addEntry(const rgraph::PaletteEntry& e, QPointF scenePos) {
    const QtNodes::NodeId id = model_.addPaletteNode(e, scenePos);
    return id;
}

QMenu* GraphScene::createSceneMenu(QPointF scenePos) {
    auto* menu = new QMenu();
    auto* action = new QWidgetAction(menu);
    auto* palette = new PaletteWidget(menu);
    palette->setMinimumSize(280, 340);
    if (paletteSource) palette->setEntries(paletteSource());
    action->setDefaultWidget(palette);
    menu->addAction(action);
    connect(palette, &PaletteWidget::chosen, this, [this, menu, scenePos](const rgraph::PaletteEntry& e) {
        addEntry(e, scenePos);
        menu->close();
    });
    palette->focusSearch();
    return menu;
}

} // namespace native::graph
