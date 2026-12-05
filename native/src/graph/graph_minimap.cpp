#include "graph/graph_minimap.h"

#include <QtNodes/internal/NodeGraphicsObject.hpp>

#include <QEvent>
#include <QGridLayout>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>

namespace native::graph {

GraphMiniMap::GraphMiniMap(QGraphicsView* view) : QWidget(view), view_(view) {
    setFixedSize(190, 130);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("Overview: click or drag to move the canvas"));
    view_->installEventFilter(this);   // keep the map in the bottom-right corner whatever the canvas size
    place();
    timer_ = new QTimer(this);
    timer_->setInterval(200);
    connect(timer_, &QTimer::timeout, this, [this] { if (isVisible()) { place(); update(); } });
    timer_->start();
}

void GraphMiniMap::place() {
    const QPoint want(view_->width() - width() - 12, view_->height() - height() - 12);
    if (pos() != want) move(want);
    raise();
}

bool GraphMiniMap::eventFilter(QObject* watched, QEvent* e) {
    if (watched == view_ && (e->type() == QEvent::Resize || e->type() == QEvent::Show || e->type() == QEvent::LayoutRequest)) place();
    return QWidget::eventFilter(watched, e);
}

QRectF GraphMiniMap::sceneArea() const {
    QRectF all;
    if (view_->scene()) all = view_->scene()->itemsBoundingRect();
    const QRectF seen = view_->mapToScene(view_->viewport()->rect()).boundingRect();
    QRectF r = all.isNull() ? seen : all.united(seen);
    const qreal pad = qMax(r.width(), r.height()) * 0.05 + 10.0;
    return r.adjusted(-pad, -pad, pad, pad);
}

QPointF GraphMiniMap::toScene(const QPoint& p) const {
    const QRectF area = sceneArea();
    const qreal s = qMin(width() / area.width(), height() / area.height());
    const QPointF off((width() - area.width() * s) / 2.0, (height() - area.height() * s) / 2.0);
    return QPointF((p.x() - off.x()) / s + area.left(), (p.y() - off.y()) / s + area.top());
}

void GraphMiniMap::paintEvent(QPaintEvent*) {
    QPainter g(this);
    g.fillRect(rect(), QColor(20, 22, 26, 215));
    g.setPen(QColor(90, 94, 104));
    g.drawRect(rect().adjusted(0, 0, -1, -1));
    const QRectF area = sceneArea();
    const qreal s = qMin(width() / area.width(), height() / area.height());
    const QPointF off((width() - area.width() * s) / 2.0, (height() - area.height() * s) / 2.0);
    auto map = [&](const QRectF& r) { return QRectF((r.left() - area.left()) * s + off.x(), (r.top() - area.top()) * s + off.y(), r.width() * s, r.height() * s); };
    if (view_->scene()) {
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(128, 131, 140));
        for (QGraphicsItem* it : view_->scene()->items()) {
            if (dynamic_cast<QtNodes::NodeGraphicsObject*>(it)) g.drawRect(map(it->sceneBoundingRect().adjusted(14, 14, -14, -14)));   // without the shadow margin of the geometry
        }
    }
    g.setBrush(Qt::NoBrush);
    g.setPen(QPen(QColor(0x3b, 0x8e, 0xea), 1.5));   // the editor accent
    g.drawRect(map(view_->mapToScene(view_->viewport()->rect()).boundingRect()));
}

void GraphMiniMap::mousePressEvent(QMouseEvent* e) { view_->centerOn(toScene(e->pos())); update(); }
void GraphMiniMap::mouseMoveEvent(QMouseEvent* e) { if (e->buttons() & Qt::LeftButton) { view_->centerOn(toScene(e->pos())); update(); } }

}  // namespace native::graph
