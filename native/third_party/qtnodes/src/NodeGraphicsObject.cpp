#include <vector>
#include "NodeGraphicsObject.hpp"
#include "AbstractGraphModel.hpp"
#include "AbstractNodeGeometry.hpp"
#include "AbstractNodePainter.hpp"
#include "BasicGraphicsScene.hpp"
#include "ConnectionGraphicsObject.hpp"
#include "ConnectionIdUtils.hpp"
#include "NodeConnectionInteraction.hpp"
#include "NodeDelegateModel.hpp"
#include "NodeGroup.hpp"
#include "StyleCollection.hpp"
#include "UndoCommands.hpp"
#include <QString>

#include <QtWidgets/QGraphicsEffect>
#include <QtWidgets/QtWidgets>

#include <cstdlib>

namespace QtNodes {

NodeGraphicsObject::NodeGraphicsObject(BasicGraphicsScene &scene, NodeId nodeId)
    : _nodeId(nodeId)
    , _graphModel(scene.graphModel())
    , _nodeState(*this)
    , _locked(false)
    , _possibleGroup(nullptr)
    , _originalGroupSize()
    , _proxyWidget(nullptr)
{
    scene.addItem(this);

    setFlag(QGraphicsItem::ItemDoesntPropagateOpacityToChildren, true);
    setFlag(QGraphicsItem::ItemIsFocusable, true);
    // Connections follow the node through itemChange(), also when the node is locked.
    setFlag(QGraphicsItem::ItemSendsScenePositionChanges, true);

    setLockedState();

    setCacheMode(QGraphicsItem::DeviceCoordinateCache);

    QJsonObject nodeStyleJson = _graphModel.nodeData(_nodeId, NodeRole::Style).toJsonObject();

    NodeStyle nodeStyle(nodeStyleJson);

    // The painted shadow is drawn by DefaultNodePainter.
    if (nodeStyle.ShadowEnabled && !nodeStyle.PaintedShadowEnabled) {
        auto effect = new QGraphicsDropShadowEffect;
        effect->setOffset(4, 4);
        effect->setBlurRadius(20);
        effect->setColor(nodeStyle.ShadowColor);

        setGraphicsEffect(effect);
    }

    setOpacity(nodeStyle.Opacity);

    setAcceptHoverEvents(true);

    setZValue((_graphModel.nodeFlags(_nodeId) & NodeFlag::Backdrop) ? -2.0 : 0);

    embedQWidget();

    nodeScene()->nodeGeometry().recomputeSize(_nodeId);

    QPointF const pos = _graphModel.nodeData<QPointF>(_nodeId, NodeRole::Position);

    setPos(pos);

    connect(&_graphModel, &AbstractGraphModel::nodeFlagsUpdated, this, [this](NodeId const nodeId) {
        if (_nodeId == nodeId)
            setLockedState();
    });
}

AbstractGraphModel &NodeGraphicsObject::graphModel() const
{
    return _graphModel;
}

BasicGraphicsScene *NodeGraphicsObject::nodeScene() const
{
    return dynamic_cast<BasicGraphicsScene *>(scene());
}

void NodeGraphicsObject::updateQWidgetEmbedPos()
{
    if (_proxyWidget) {
        AbstractNodeGeometry &geometry = nodeScene()->nodeGeometry();
        _proxyWidget->setPos(geometry.widgetPosition(_nodeId));
    }
}

void NodeGraphicsObject::embedQWidget()
{
    AbstractNodeGeometry &geometry = nodeScene()->nodeGeometry();
    geometry.recomputeSize(_nodeId);

    if (auto w = _graphModel.nodeData(_nodeId, NodeRole::Widget).value<QWidget *>()) {
        _proxyWidget = new QGraphicsProxyWidget(this);

        _proxyWidget->setWidget(w);

        _proxyWidget->setPreferredWidth(5);

        geometry.recomputeSize(_nodeId);

        if (w->sizePolicy().verticalPolicy() & QSizePolicy::ExpandFlag) {
            unsigned int widgetHeight = geometry.size(_nodeId).height()
                                        - geometry.captionRect(_nodeId).height();

            // If the widget wants to use as much vertical space as possible, set
            // it to have the geom's equivalentWidgetHeight.
            _proxyWidget->setMinimumHeight(widgetHeight);
        }

        updateQWidgetEmbedPos();

        //update();

        _proxyWidget->setOpacity(1.0);
        _proxyWidget->setFlag(QGraphicsItem::ItemIgnoresParentOpacity);
    }
}

void NodeGraphicsObject::setLockedState()
{
    bool const modelLocked = _graphModel.nodeFlags(_nodeId).testFlag(NodeFlag::Locked);

    // The model lock and the group lock both write these flags. Set them in one place,
    // so that one lock does not undo the other.
    setFlag(QGraphicsItem::ItemIsMovable, !modelLocked);
    setFlag(QGraphicsItem::ItemIsSelectable, !modelLocked && !_locked);
    setFlag(QGraphicsItem::ItemIsFocusable, !_locked);
}

QRectF NodeGraphicsObject::boundingRect() const
{
    AbstractNodeGeometry &geometry = nodeScene()->nodeGeometry();
    return geometry.boundingRect(_nodeId);
    //return NodeGeometry(_nodeId, _graphModel, nodeScene()).boundingRect();
}

void NodeGraphicsObject::setGeometryChanged()
{
    prepareGeometryChange();
}

void NodeGraphicsObject::setNodeGroup(std::shared_ptr<NodeGroup> group)
{
    _nodeGroup = group;
}

void NodeGraphicsObject::moveConnections() const
{
    auto const &connected = _graphModel.allConnectionIds(_nodeId);

    for (auto &cnId : connected) {
        auto cgo = nodeScene()->connectionGraphicsObject(cnId);

        if (cgo)
            cgo->move();
    }
}

void NodeGraphicsObject::updateGroupGeometry() const
{
    // The box of the group contains this node, so it follows each change of the node area.
    if (auto group = _nodeGroup.lock())
        group->groupGraphicsObject().updateGeometry();
}

void NodeGraphicsObject::reactToConnection(ConnectionGraphicsObject const *cgo)
{
    _nodeState.storeConnectionForReaction(cgo);

    update();
}

void NodeGraphicsObject::paint(QPainter *painter, QStyleOptionGraphicsItem const *option, QWidget *)
{
    QString tooltip;
    QVariant var = _graphModel.nodeData(_nodeId, NodeRole::ValidationState);
    if (var.canConvert<NodeValidationState>()) {
        auto state = var.value<NodeValidationState>();
        if (state._state != NodeValidationState::State::Valid) {
            tooltip = state._stateMessage;
        }
    }
    setToolTip(tooltip);

    painter->setClipRect(option->exposedRect);

    nodeScene()->nodePainter().paint(painter, *this);
}

QVariant NodeGraphicsObject::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (change == ItemScenePositionHasChanged && scene()) {
        moveConnections();
        updateGroupGeometry();
    }

    return QGraphicsObject::itemChange(change, value);
}

void NodeGraphicsObject::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    // Position updates from setup or undo must not count as a drag.
    nodeScene()->_nodeDrag = false;
    _snapDrag = false;

    // A new press starts a new drag. Its moves must not merge into an earlier undo step.
    MoveNodeCommand::beginMove();

    if (_graphModel.nodeFlags(_nodeId) & NodeFlag::Locked) {
        return;
    }

    if (_locked) {
        nodeScene()->clearSelection();
        return;
    }

    AbstractNodeGeometry &geometry = nodeScene()->nodeGeometry();

    bool portHit = false;
    for (PortType portToCheck : {PortType::In, PortType::Out}) {
        QPointF nodeCoord = sceneTransform().inverted().map(event->scenePos());

        PortIndex const portIndex = geometry.checkPortHit(_nodeId, portToCheck, nodeCoord);

        if (portIndex == InvalidPortIndex)
            continue;

        portHit = true;

        auto const &connected = _graphModel.connections(_nodeId, portToCheck, portIndex);

        // Unreal's pin handling:
        //   Alt+click        breaks the pin's wires (one undo step)
        //   Ctrl+drag        picks up an existing wire and moves its loose end
        //   drag             starts a NEW wire from the pin; a wire the pin already has stays until the new one is made (then a port that
        //                    takes one wire gives it up, inside the same undo step: ConnectCommand)
        if (event->modifiers().testFlag(Qt::AltModifier)) {
            if (!connected.empty()) {
                std::vector<ConnectionId> const wires(connected.begin(), connected.end());
                nodeScene()->undoStack().beginMacro(QStringLiteral("Break links"));
                for (ConnectionId const &c : wires)
                    nodeScene()->undoStack().push(new DisconnectCommand(nodeScene(), c));
                nodeScene()->undoStack().endMacro();
            }
            event->accept();
            return;
        }
        if (!connected.empty() && event->modifiers().testFlag(Qt::ControlModifier)) {
            auto const &cnId = *connected.begin();
            NodeConnectionInteraction interaction(*this,
                                                  *nodeScene()->connectionGraphicsObject(cnId),
                                                  *nodeScene());
            if (_graphModel.detachPossible(cnId))
                interaction.disconnect(portToCheck);
        } else {
            ConnectionId const incompleteConnectionId = makeIncompleteConnectionId(_nodeId,
                                                                                   portToCheck,
                                                                                   portIndex);

            // From the moment of creation a draft connection
            // grabs the mouse events and waits for the mouse button release
            nodeScene()->makeDraftConnection(incompleteConnectionId);
        }
    }

    if (_graphModel.nodeFlags(_nodeId) & NodeFlag::Resizable) {
        auto pos = event->pos();
        bool const hit = geometry.resizeHandleRect(_nodeId).contains(QPoint(pos.x(), pos.y()));
        _nodeState.setResizing(hit);
    }

    // Grabbing a backdrop (comment box) by its title takes the nodes inside it along.
    if ((_graphModel.nodeFlags(_nodeId) & NodeFlag::Backdrop) && !_nodeState.resizing()
        && !isSelected() && !event->modifiers().testFlag(Qt::ControlModifier)) {
        scene()->clearSelection();
        setSelected(true);
        QRectF const area = mapRectToScene(QRectF(QPointF(0, 0), QSizeF(nodeScene()->nodeGeometry().size(_nodeId))));
        for (QGraphicsItem *item : scene()->items(area.adjusted(-14, -14, 14, 14), Qt::ContainsItemShape)) {
            auto *other = qgraphicsitem_cast<NodeGraphicsObject *>(item);
            if (other && other != this && !(_graphModel.nodeFlags(other->nodeId()) & NodeFlag::Backdrop))
                other->setSelected(true);
        }
    }

    // Remember where this drag started (not on a port, not while resizing), so mouseMoveEvent can snap the node.
    _snapDrag = !portHit && !_nodeState.resizing();
    _pressScenePos = event->scenePos();
    _pressNodePos = pos();

    QGraphicsObject::mousePressEvent(event);

    if (isSelected()) {
        Q_EMIT nodeScene()->nodeSelected(_nodeId);
    }
}

void NodeGraphicsObject::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
    // Deselect all other items after this one is selected.
    // Unless we press a CTRL button to add the item to the selected group before
    // starting moving.
    if (!isSelected()) {
        if (!event->modifiers().testFlag(Qt::ControlModifier))
            scene()->clearSelection();

        setSelected(true);
    }

    if (_nodeState.resizing()) {
        auto diff = event->pos() - event->lastPos();

        if (auto w = _graphModel.nodeData<QWidget *>(_nodeId, NodeRole::Widget)) {
            prepareGeometryChange();

            auto oldSize = w->size();

            oldSize += QSize(diff.x(), diff.y());

            w->resize(oldSize);

            AbstractNodeGeometry &geometry = nodeScene()->nodeGeometry();

            // Passes the new size to the model.
            geometry.recomputeSize(_nodeId);

            update();

            moveConnections();
            updateGroupGeometry();

            event->accept();
        } else {
            prepareGeometryChange();
            nodeScene()->nodeGeometry().resizeBy(_nodeId, event->pos() - event->lastPos());
            update();
            moveConnections();
            updateGroupGeometry();
            event->accept();
        }
    } else {
        if (event->lastPos() != event->pos()) {
            auto diff = event->pos() - event->lastPos();

            // Grid snapping: the node takes the position the scene asks for (snapNodePosition), computed from the
            // press so the snap does not accumulate; the other selected nodes move by the same diff.
            if (_snapDrag && nodeScene()) {
                auto const currentPos = _graphModel.nodeData<QPointF>(_nodeId, NodeRole::Position);
                auto const desired = _pressNodePos + (event->scenePos() - _pressScenePos);
                auto const target = nodeScene()->snapNodePosition(_nodeId, desired, event->modifiers());
                diff = target - currentPos;
            }

            // The model moves the nodes, the scene follows its signals.
            // itemChange() then moves the connections of each moved node.
            if (!qFuzzyIsNull(diff.x()) || !qFuzzyIsNull(diff.y()))
                nodeScene()->undoStack().push(new MoveNodeCommand(nodeScene(), diff));

            if (nodeScene()->groupingEnabled()) {
                if (auto nodeGroup = _nodeGroup.lock(); nodeGroup) {
                    nodeGroup->groupGraphicsObject().moveConnections();
                } else {
                    // _originalGroupSize is the box before it grew to show this node.
                    if (_possibleGroup) {
                        if (!boundingRect().intersects(mapRectFromScene(_originalGroupSize))) {
                            _possibleGroup->unsetPossibleChild();
                            _possibleGroup = nullptr;
                            _originalGroupSize = QRectF();
                        }
                    } else {
                        for (QGraphicsItem *item : collidingItems()) {
                            auto ggo = qgraphicsitem_cast<GroupGraphicsObject *>(item);
                            if (ggo && !ggo->locked()) {
                                _possibleGroup = ggo;
                                _originalGroupSize = ggo->mapRectToScene(ggo->rect());
                                ggo->setPossibleChild(this);
                                break;
                            }
                        }
                    }
                }
            }
        }
        event->ignore();
    }

    QRectF r = nodeScene()->sceneRect();

    r = r.united(mapToScene(boundingRect()).boundingRect());

    nodeScene()->setSceneRect(r);
}

void NodeGraphicsObject::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
    _nodeState.setResizing(false);

    QGraphicsObject::mouseReleaseEvent(event);

    // position connections precisely after fast node move
    moveConnections();

    if (_possibleGroup) {
        if (nodeScene()->groupingEnabled() && _nodeGroup.expired())
            nodeScene()->addNodeToGroup(_nodeId, _possibleGroup->group().id());
        _possibleGroup->unsetPossibleChild();
        _possibleGroup = nullptr;
        _originalGroupSize = QRectF();
    }

    nodeScene()->nodeClicked(_nodeId);
}

QPainterPath NodeGraphicsObject::shape() const
{
    if (_graphModel.nodeFlags(_nodeId) & NodeFlag::Backdrop) {
        AbstractNodeGeometry &geometry = nodeScene()->nodeGeometry();
        QPainterPath path;
        path.addRect(geometry.captionRect(_nodeId));
        path.addRect(QRectF(geometry.resizeHandleRect(_nodeId)));
        return path;
    }
    QPainterPath path;
    path.addRect(boundingRect());
    return path;
}

void NodeGraphicsObject::hoverEnterEvent(QGraphicsSceneHoverEvent *event)
{
    if (_graphModel.nodeFlags(_nodeId) & NodeFlag::Backdrop) {
        _nodeState.setHovered(true);
        update();
        event->accept();
        return;
    }
    // bring all the colliding nodes to background
    // Only raised items change. Check the z value before the collision test.
    // A collision test with a connection builds its stroke, and connections are not raised.
    QList<QGraphicsItem *> const items = scene()->items();

    for (QGraphicsItem *item : items) {
        if (item == this || item->zValue() <= 0.0)
            continue;

        if (qgraphicsitem_cast<GroupGraphicsObject *>(item))
            continue;

        if (collidesWithItem(item))
            item->setZValue(0.0);
    }

    // bring this node forward
    setZValue(1.0);

    _nodeState.setHovered(true);

    update();

    Q_EMIT nodeScene()->nodeHovered(_nodeId, event->screenPos());

    event->accept();
}

void NodeGraphicsObject::hoverLeaveEvent(QGraphicsSceneHoverEvent *event)
{
    _nodeState.setHovered(false);

    if (!(_graphModel.nodeFlags(_nodeId) & NodeFlag::Backdrop))
        setZValue(0.0);

    update();

    Q_EMIT nodeScene()->nodeHoverLeft(_nodeId);

    event->accept();
}

void NodeGraphicsObject::hoverMoveEvent(QGraphicsSceneHoverEvent *event)
{
    auto pos = event->pos();

    //NodeGeometry geometry(_nodeId, _graphModel, nodeScene());
    AbstractNodeGeometry &geometry = nodeScene()->nodeGeometry();

    if ((_graphModel.nodeFlags(_nodeId) & NodeFlag::Resizable)
        && geometry.resizeHandleRect(_nodeId).contains(QPoint(pos.x(), pos.y()))) {
        setCursor(QCursor(Qt::SizeFDiagCursor));
    } else {
        setCursor(QCursor());
    }

    // the pin under the mouse says what it is
    QString tip;
    if (nodeScene()->pinTip) {
        for (PortType t : {PortType::In, PortType::Out}) {
            PortIndex const i = geometry.checkPortHit(_nodeId, t, pos);
            if (i != InvalidPortIndex) { tip = nodeScene()->pinTip(_nodeId, t, i); break; }
        }
    }
    if (tip.isEmpty()) {   // not on a pin: what the compiler says about this node, if anything
        QVariant const v = _graphModel.nodeData(_nodeId, NodeRole::ValidationState);
        if (v.canConvert<NodeValidationState>()) {
            auto const st = v.value<NodeValidationState>();
            if (st._state != NodeValidationState::State::Valid)
                tip = st._stateMessage;
        }
    }
    if (tip != toolTip())
        setToolTip(tip);

    event->accept();
}

void NodeGraphicsObject::mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event)
{
    QGraphicsItem::mouseDoubleClickEvent(event);

    Q_EMIT nodeScene()->nodeDoubleClicked(_nodeId);
}

void NodeGraphicsObject::contextMenuEvent(QGraphicsSceneContextMenuEvent *event)
{
    Q_EMIT nodeScene()->nodeContextMenu(_nodeId, mapToScene(event->pos()));
}

void NodeGraphicsObject::lock(bool locked)
{
    _locked = locked;

    setLockedState();
}

QJsonObject NodeGraphicsObject::save() const
{
    QJsonObject nodeJson = _graphModel.saveNode(_nodeId);
    if (nodeJson.isEmpty()) {
        nodeJson["id"] = QString::number(_nodeId);
        QJsonObject obj;
        obj["x"] = pos().x();
        obj["y"] = pos().y();
        nodeJson["position"] = obj;
    }

    return nodeJson;
}
} // namespace QtNodes
