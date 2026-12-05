// graph/graph_minimap -- a small overview of the whole graph drawn over a corner of the node canvas. It shows every node as a box and the part the
// canvas currently displays as a frame; click or drag inside it to move the canvas there.
// Thread: UI thread only.
#pragma once

#include <QWidget>

class QGraphicsView;
class QTimer;

namespace native::graph {

class GraphMiniMap : public QWidget {
    Q_OBJECT
public:
    explicit GraphMiniMap(QGraphicsView* view);   // child of the view's viewport; follows its bottom-right corner
    // Scene rectangle shown by the map: all items plus the visible area, padded. Public for tests.
    QRectF sceneArea() const;

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    QPointF toScene(const QPoint& p) const;
    void place();

    QGraphicsView* view_;
    QTimer* timer_;
};

}  // namespace native::graph
