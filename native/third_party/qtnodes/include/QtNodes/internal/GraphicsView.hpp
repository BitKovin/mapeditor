#pragma once

#include <QtWidgets/QGraphicsView>

#include "Definitions.hpp"
#include "Export.hpp"

class QLineEdit;

namespace QtNodes {

class BasicGraphicsScene;

/**
 * @brief A central view able to render objects from `BasicGraphicsScene`.
 */
class NODE_EDITOR_PUBLIC GraphicsView : public QGraphicsView
{
    Q_OBJECT
public:
    struct ScaleRange
    {
        double minimum = 0;
        double maximum = 0;
    };

public:
    GraphicsView(QWidget *parent = Q_NULLPTR);
    GraphicsView(BasicGraphicsScene *scene, QWidget *parent = Q_NULLPTR);

    GraphicsView(const GraphicsView &) = delete;
    GraphicsView operator=(const GraphicsView &) = delete;

    QAction *clearSelectionAction() const;

    QAction *deleteSelectionAction() const;

    void setScene(BasicGraphicsScene *scene);

    void centerScene();

    /// @brief max=0/min=0 indicates infinite zoom in/out
    void setScaleRange(double minimum = 0, double maximum = 0);

    void setScaleRange(ScaleRange range);

    double getScale() const;

    BasicGraphicsScene *getNodeScene() { return nodeScene(); }

    /// The two grid steps the background is drawn with (scene units); defaults 15 / 150.
    void setGridSteps(double fine, double coarse) { _fineGridStep = fine; _coarseGridStep = coarse; viewport()->update(); }

public Q_SLOTS:
    void scaleUp();

    void scaleDown();

    void setupScale(double scale);

    virtual void onDeleteSelectedObjects();

    virtual void onDuplicateSelectedObjects();

    virtual void onCopySelectedObjects();

    /// Puts the selected nodes into a new group. Does nothing when grouping is disabled.
    virtual void onGroupSelectedObjects();

    virtual void onPasteObjects();

    void zoomFitAll();

    void zoomFitSelected();

Q_SIGNALS:
    void scaleChanged(double scale);

protected:
    void contextMenuEvent(QContextMenuEvent *event) override;

    void wheelEvent(QWheelEvent *event) override;

    void keyPressEvent(QKeyEvent *event) override;

    void keyReleaseEvent(QKeyEvent *event) override;

    void mousePressEvent(QMouseEvent *event) override;

    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

    void drawBackground(QPainter *painter, const QRectF &r) override;

    void showEvent(QShowEvent *event) override;

protected:
    BasicGraphicsScene *nodeScene();

    /// Computes scene position for pasting the copied/duplicated node groups.
    QPointF scenePastePosition();

private:
    QAction *_clearSelectionAction = nullptr;
    QAction *_deleteSelectionAction = nullptr;
    QAction *_cutSelectionAction = nullptr;
    QAction *_duplicateSelectionAction = nullptr;
    QAction *_copySelectionAction = nullptr;
    QAction *_pasteAction = nullptr;
    QAction *_groupSelectionAction = nullptr;

    QPointF _clickPos;
    // Unreal Blueprint controls: the right (or middle) button pans, a right click without a drag opens the menu
    bool _panning = false;
    bool _panMoved = false;
    bool _suppressMenu = false;   // the system sends the context menu after the release: not after a pan
    QPoint _panLast;
    QPoint _panStart;
    ScaleRange _scaleRange;
    double _fineGridStep = 15.0;
    double _coarseGridStep = 150.0;

    QLineEdit *_labelEdit = nullptr;
    NodeId _editingNodeId = InvalidNodeId;
};
} // namespace QtNodes
