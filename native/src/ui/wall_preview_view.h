// ui/wall_preview_view -- the wall preview of the Texture Properties window (PG.4 / PG.5): the draft texture on a wall of a chosen size, its right and top edges dragged
// to resize it, the alternate texture dragged to set its phase, the heat map and the generated cuts. The pieces come from tools/texturing/wall_preview.
// Thread: UI thread only.
#pragma once

#include <QImage>
#include <QWidget>

#include <functional>
#include <map>
#include <string>

#include "tools/texturing/wall_preview.h"

namespace native::ui {

class WallPreviewView : public QWidget {
    Q_OBJECT
public:
    explicit WallPreviewView(QWidget* parent = nullptr);
    QSize sizeHint() const override { return {420, 420}; }
    void setImages(std::function<QImage(const std::string&)> loader) { loader_ = std::move(loader); images_.clear(); }
    // The draft being edited and where the sizes of other textures come from.
    void setTexture(const core::texplan::TexInfo& draft, core::texplan::InfoFn lookup);
    void setWall(double width, double height);
    void setScale(double mul);
    void setHeat(bool on);
    void setCuts(bool on);
    double wallWidth() const { return wallW_; }
    double wallHeight() const { return wallH_; }
    const native::tools::tex::WallPicture& picture() const { return picture_; }
    // "Too many pieces..." when the wall cannot be cut; the line under the picture.
    QString warning() const;
    QString info() const;
    // Pointer in widget pixels (the mouse events call these; tests too).
    void press(const QPointF& p);
    void move(const QPointF& p);
    void release();
    QPointF toPixel(double x, double y) const;   // wall metres (y up) -> widget pixels

signals:
    void wallResized(double width, double height);
    void altDragged(int axis, double u, double v);   // the new phase of the alternate texture of `axis`
    void redrawn();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;

private:
    double pixelsPerMetre() const;
    int altAxisAt(const QPointF& p) const;   // 0 / 1: the alternate texture of that axis is under p; -1: none
    void rebuild();
    const QImage& image(const std::string& texture);

    std::function<QImage(const std::string&)> loader_;
    std::map<std::string, QImage> images_;
    core::texplan::TexInfo draft_;
    core::texplan::InfoFn lookup_;
    native::tools::tex::WallPicture picture_;
    double wallW_ = 4, wallH_ = 5, mul_ = 1;
    bool heat_ = false, cuts_ = false;
    enum class Drag { None, Width, Height, Alt } drag_ = Drag::None;
    int dragAxis_ = 0;
    double dragScale_ = 1;
    QPointF last_;
};

} // namespace native::ui
