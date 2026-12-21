// ui/wall_preview_view -- see wall_preview_view.h.
#include "ui/wall_preview_view.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

#include "tools/texturing/density.h"

namespace native::ui {

namespace tex = tools::tex;

namespace {
constexpr double kMargin = 26, kGripPx = 8, kMinWall = 0.5, kMaxWall = 16;
double snapWall(double v) { return std::clamp(std::round(v * 20) / 20, kMinWall, kMaxWall); }
QColor heat(double octaves, int alpha) {
    const auto c = tex::heatColor(octaves);
    return QColor(static_cast<int>(c[0] * 255), static_cast<int>(c[1] * 255), static_cast<int>(c[2] * 255), alpha);
}
} // namespace

WallPreviewView::WallPreviewView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("wallPreview"));
    setMinimumSize(280, 280);
    setMouseTracking(true);
}

void WallPreviewView::setTexture(const core::texplan::TexInfo& draft, core::texplan::InfoFn lookup) {
    draft_ = draft;
    lookup_ = std::move(lookup);
    rebuild();
}
void WallPreviewView::setWall(double width, double height) {
    wallW_ = std::clamp(width, kMinWall, kMaxWall);
    wallH_ = std::clamp(height, kMinWall, kMaxWall);
    rebuild();
}
void WallPreviewView::setScale(double mul) {
    mul_ = std::clamp(mul, 0.125, 8.0);
    rebuild();
}
void WallPreviewView::setHeat(bool on) {
    heat_ = on;
    rebuild();
}
void WallPreviewView::setCuts(bool on) {
    cuts_ = on;
    rebuild();
}

void WallPreviewView::rebuild() {
    picture_ = draft_.width > 0 && draft_.height > 0 ? tex::wallPicture(draft_, lookup_, wallW_, wallH_, mul_) : tex::WallPicture{};
    update();
    emit redrawn();
}

QString WallPreviewView::warning() const {
    const bool special = draft_.props.u.mode != core::texplan::AxisMode::Repeat || draft_.props.v.mode != core::texplan::AxisMode::Repeat;
    return !picture_.cut && special ? QStringLiteral("Too many pieces for this wall size: drawn as a plain repeat.") : QString();
}

QString WallPreviewView::info() const {
    if (!(draft_.width > 0 && draft_.height > 0)) return QStringLiteral("(texture not loaded)");
    const core::texplan::V2 n = core::texplan::naturalSize(draft_);
    QString s = QStringLiteral("%1 x %2 px at %3 px/m = %4 x %5 m per repeat. %6 pieces.").arg(draft_.width).arg(draft_.height).arg(draft_.ppm, 0, 'f', 1).arg(n[0], 0, 'f', 2).arg(n[1], 0, 'f', 2).arg(picture_.pieces.size());
    if (heat_) s += QStringLiteral(" Heat map: ") + QString::fromStdString(tex::heatLabel(-std::log2(mul_))) + QStringLiteral(".");
    return s;
}

double WallPreviewView::pixelsPerMetre() const { return std::max(1.0, std::min((width() - 2 * kMargin) / wallW_, (height() - 2 * kMargin) / wallH_)); }

QPointF WallPreviewView::toPixel(double x, double y) const {
    const double s = pixelsPerMetre();
    return {kMargin + x * s, height() - kMargin - y * s};
}

const QImage& WallPreviewView::image(const std::string& texture) {
    auto it = images_.find(texture);
    if (it == images_.end()) it = images_.emplace(texture, loader_ ? loader_(texture) : QImage()).first;
    return it->second;
}

int WallPreviewView::altAxisAt(const QPointF& p) const {
    const double s = pixelsPerMetre();
    const double wx = (p.x() - kMargin) / s, wy = (height() - kMargin - p.y()) / s;
    for (const tex::PreviewPiece& piece : picture_.pieces) {
        if (piece.texture == draft_.path) continue;
        bool positive = false, negative = false;
        for (size_t i = 0; i < piece.poly.size(); ++i) {
            const tex::Point &a = piece.poly[i], &b = piece.poly[(i + 1) % piece.poly.size()];
            const double side = (b[0] - a[0]) * (wy - a[1]) - (b[1] - a[1]) * (wx - a[0]);
            positive = positive || side > 1e-9;
            negative = negative || side < -1e-9;
        }
        if (positive && negative) continue;
        if (draft_.props.v.alt && draft_.props.v.alt->texture == piece.texture) return 1;
        if (draft_.props.u.alt && draft_.props.u.alt->texture == piece.texture) return 0;
    }
    return -1;
}

void WallPreviewView::press(const QPointF& p) {
    const QPointF corner = toPixel(wallW_, wallH_), origin = toPixel(0, 0);
    drag_ = Drag::None;
    if (std::fabs(p.x() - corner.x()) <= kGripPx && p.y() >= corner.y() - kGripPx && p.y() <= origin.y()) drag_ = Drag::Width;
    else if (std::fabs(p.y() - corner.y()) <= kGripPx && p.x() >= origin.x() && p.x() <= corner.x() + kGripPx) drag_ = Drag::Height;
    else if (const int axis = altAxisAt(p); axis >= 0) {
        drag_ = Drag::Alt;
        dragAxis_ = axis;
    }
    dragScale_ = pixelsPerMetre();   // the scale the drag began with: the picture refits while the wall changes
    last_ = p;
}

void WallPreviewView::move(const QPointF& p) {
    if (drag_ == Drag::None) {
        const QPointF corner = toPixel(wallW_, wallH_);
        if (std::fabs(p.x() - corner.x()) <= kGripPx) setCursor(Qt::SizeHorCursor);
        else if (std::fabs(p.y() - corner.y()) <= kGripPx) setCursor(Qt::SizeVerCursor);
        else if (altAxisAt(p) >= 0) setCursor(Qt::SizeAllCursor);
        else unsetCursor();
        return;
    }
    if (drag_ == Drag::Alt) {
        const auto& alt = dragAxis_ == 1 ? draft_.props.v.alt : draft_.props.u.alt;
        const core::texplan::TexInfo* info = alt && lookup_ ? lookup_(alt->texture) : nullptr;
        if (info) {
            const tex::Point off = tex::dragAltOffset({alt->offset[0], alt->offset[1]}, (p.x() - last_.x()) / dragScale_, -(p.y() - last_.y()) / dragScale_, *info, mul_);
            emit altDragged(dragAxis_, off[0], off[1]);
        }
        last_ = p;
        return;
    }
    const double metres = drag_ == Drag::Width ? (p.x() - kMargin) / dragScale_ : (height() - kMargin - p.y()) / dragScale_;
    if (drag_ == Drag::Width) wallW_ = snapWall(metres);
    else wallH_ = snapWall(metres);
    rebuild();
    emit wallResized(wallW_, wallH_);
}

void WallPreviewView::release() { drag_ = Drag::None; }

void WallPreviewView::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) press(e->position());
}
void WallPreviewView::mouseMoveEvent(QMouseEvent* e) { move(e->position()); }
void WallPreviewView::mouseReleaseEvent(QMouseEvent*) { release(); }

void WallPreviewView::paintEvent(QPaintEvent*) {
    QPainter g(this);
    g.fillRect(rect(), QColor(0x16, 0x16, 0x16));
    const double s = pixelsPerMetre();
    const QPointF topLeft = toPixel(0, wallH_);
    const QRectF wall(topLeft, QSizeF(wallW_ * s, wallH_ * s));
    const auto canvas = [this](const tex::Point& q) {
        const QPointF p = toPixel(q[0], q[1]);
        return tex::Point{p.x(), p.y()};
    };
    const auto outline = [&](const tex::PreviewPiece& piece) {
        QPainterPath path;
        for (size_t i = 0; i < piece.poly.size(); ++i) {
            const QPointF p = toPixel(piece.poly[i][0], piece.poly[i][1]);
            if (i == 0) path.moveTo(p);
            else path.lineTo(p);
        }
        path.closeSubpath();
        return path;
    };
    g.save();
    g.setClipRect(wall);
    for (const tex::PreviewPiece& piece : picture_.pieces) {
        const QImage& img = image(piece.texture);
        const auto m = img.isNull() ? std::nullopt : tex::pieceTransform(piece, canvas, img.width(), img.height());
        if (!m) {
            g.fillPath(outline(piece), QColor(0x33, 0x33, 0x33));
            continue;
        }
        QBrush brush(img);
        brush.setTransform(QTransform((*m)[0], (*m)[1], (*m)[2], (*m)[3], (*m)[4], (*m)[5]));
        g.fillPath(outline(piece), brush);
    }
    if (heat_) g.fillRect(wall, heat(-std::log2(mul_), 140));
    if (cuts_) {
        for (const tex::PreviewPiece& piece : picture_.pieces) {
            g.setPen(QColor(255, 255, 255, 140));
            g.setBrush(Qt::NoBrush);
            g.drawPath(outline(piece));
            for (const tex::Point& q : piece.poly) {
                const QPointF p = toPixel(q[0], q[1]);
                g.fillRect(QRectF(p.x() - 2, p.y() - 2, 4, 4), QColor(0xff, 0xd2, 0x4a));
            }
        }
    }
    g.restore();
    // where the first texture ends and the continuation starts
    g.setPen(QPen(QColor(0x0a, 0x84, 0xe8), 1, Qt::DashLine));
    const core::texplan::V2 n = draft_.width > 0 ? core::texplan::naturalSize(draft_) : core::texplan::V2{0, 0};
    const auto& u = draft_.props.u;
    const auto& v = draft_.props.v;
    if (v.mode == core::texplan::AxisMode::Anchor) {
        const double y = v.anchor == core::texplan::AnchorSide::End ? n[1] * mul_ : wallH_ - n[1] * mul_;
        if (y > 0 && y < wallH_) g.drawLine(toPixel(0, y), toPixel(wallW_, y));
    }
    if (u.mode == core::texplan::AxisMode::Anchor) {
        const double x = u.anchor == core::texplan::AnchorSide::Start ? n[0] * mul_ : wallW_ - n[0] * mul_;
        if (x > 0 && x < wallW_) g.drawLine(toPixel(x, 0), toPixel(x, wallH_));
    }
    g.setPen(QColor(0x88, 0x88, 0x88));
    g.setBrush(Qt::NoBrush);
    g.drawRect(wall);
    // the ruler, in metres
    for (int m = 0; m <= static_cast<int>(wallW_); ++m) {
        const QPointF p = toPixel(m, 0);
        g.drawLine(p, p + QPointF(0, m % 5 == 0 ? 7 : 4));
        if (m % 2 == 0) g.drawText(p + QPointF(-3, 17), QString::number(m));
    }
    for (int m = 0; m <= static_cast<int>(wallH_); ++m) {
        const QPointF p = toPixel(0, m);
        g.drawLine(p, p - QPointF(m % 5 == 0 ? 7 : 4, 0));
        if (m % 2 == 0) g.drawText(QPointF(3, p.y() + 3), QString::number(m));
    }
    const QColor grip(0x0a, 0x84, 0xe8);
    g.fillRect(QRectF(wall.right(), wall.top(), 5, wall.height()), grip);
    g.fillRect(QRectF(wall.left(), wall.top() - 5, wall.width(), 5), grip);
    if (heat_) {   // the legend: blurrier to the left, sharper to the right
        const double w = std::min(200.0, width() - 2 * kMargin);
        for (int x = 0; x < static_cast<int>(w); ++x) g.fillRect(QRectF(width() - kMargin - w + x, 4, 1, 10), heat((x / (w - 1) * 2 - 1) * 2, 255));
    }
}

} // namespace native::ui
