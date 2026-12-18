// ui/cursors -- the QCursor of every tools::CursorId (DX.1); see the header.
#include "ui/cursors.h"

#include <QHash>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QSvgRenderer>

#include <cmath>
#include <optional>

#include "ui/icons.h"

namespace native::ui {

namespace {

// The standard Qt shapes; nullopt for the cursors this module paints itself.
std::optional<Qt::CursorShape> standardShape(tools::CursorId id) {
    switch (id) {
        case tools::CursorId::Arrow: return Qt::ArrowCursor;
        case tools::CursorId::Crosshair: return Qt::CrossCursor;
        case tools::CursorId::Move: return Qt::SizeAllCursor;
        case tools::CursorId::Scale: return Qt::SizeFDiagCursor;
        case tools::CursorId::SizeHor: return Qt::SizeHorCursor;
        case tools::CursorId::SizeVer: return Qt::SizeVerCursor;
        case tools::CursorId::SizeFDiag: return Qt::SizeFDiagCursor;
        case tools::CursorId::SizeBDiag: return Qt::SizeBDiagCursor;
        case tools::CursorId::Forbidden: return Qt::ForbiddenCursor;
        case tools::CursorId::Busy: return Qt::BusyCursor;
        case tools::CursorId::ArrowPlus:
        case tools::CursorId::CrosshairRuler:
        case tools::CursorId::CrosshairKnife:
        case tools::CursorId::Rotate: break;
    }
    return std::nullopt;
}

// One icon: the black drawing scaled one pixel larger around the white one, so every white stroke keeps a 1 px black outline on any background.
void drawIcon(QPainter& p, const QString& name, qreal x, qreal y, qreal size) {
    const QString black = ui::iconSvg(name.toStdString(), Qt::black);
    const QString white = ui::iconSvg(name.toStdString(), Qt::white);
    QSvgRenderer rb(black.toUtf8());
    rb.render(&p, QRectF(x - 1, y - 1, size + 2, size + 2));
    QSvgRenderer rw(white.toUtf8());
    rw.render(&p, QRectF(x, y, size, size));
}

// The crosshair of the two point tools: two 2 px lines through (15, 15) with a 3 px gap at the centre, black under and white over.
void drawCrosshair(QPainter& p) {
    const QPointF h1a{0, 15}, h1b{13.5, 15}, h2a{16.5, 15}, h2b{32, 15};
    const QPointF v1a{15, 0}, v1b{15, 13.5}, v2a{15, 16.5}, v2b{15, 32};
    for (const QColor& c : {QColor(Qt::black), QColor(Qt::white)}) {
        QPen pen(c, c == QColor(Qt::white) ? 2.0 : 4.0);
        pen.setCapStyle(Qt::FlatCap);
        p.setPen(pen);
        p.drawLine(h1a, h1b);
        p.drawLine(h2a, h2b);
        p.drawLine(v1a, v1b);
        p.drawLine(v2a, v2b);
    }
}

struct Key {
    int id = 0;
    int dpr = 0;   // the device pixel ratio in hundredths
    bool operator==(const Key&) const = default;
};
size_t qHash(const Key& k, size_t seed) { return seed * 131u + std::hash<int>()(k.id) * 31u + std::hash<int>()(k.dpr); }

QHash<Key, QCursor>& cursorCache() {
    static QHash<Key, QCursor> c;
    return c;
}

} // namespace

QPixmap cursorPixmap(tools::CursorId id, qreal dpr) {
    if (standardShape(id)) return {};
    const int side = std::max(1, static_cast<int>(std::lround(32 * dpr)));
    QPixmap pm(side, side);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    switch (id) {
        case tools::CursorId::ArrowPlus: {   // the arrow (hot spot 0, 0) plus the "plus" badge
            const QPointF pts[] = {{0, 0}, {0, 16}, {4, 12.5}, {6.6, 18.4}, {9, 17.3}, {6.4, 11.5}, {11.5, 11.5}};
            QPolygonF arrow;
            for (const QPointF& pt : pts) arrow << pt;
            p.setPen(QPen(Qt::black, 1));
            p.setBrush(Qt::white);
            p.drawPolygon(arrow);
            drawIcon(p, QStringLiteral("plus"), 16, 16, 12);
            break;
        }
        case tools::CursorId::CrosshairRuler:
        case tools::CursorId::CrosshairKnife: {   // the crosshair (hot spot 15, 15) plus the tool's badge
            drawCrosshair(p);
            drawIcon(p, id == tools::CursorId::CrosshairRuler ? QStringLiteral("measure") : QStringLiteral("edge"), 17, 17, 12);
            break;
        }
        case tools::CursorId::Rotate:   // the rotate icon, centred, hot spot at the centre
            drawIcon(p, QStringLiteral("rotate"), 6, 6, 20);
            break;
        default: break;
    }
    return pm;
}

QCursor cursorFor(tools::CursorId id, qreal devicePixelRatio) {
    const Key key{static_cast<int>(id), qRound(devicePixelRatio * 100)};
    auto it = cursorCache().find(key);
    if (it != cursorCache().end()) return it.value();
    QCursor c;
    if (const auto shape = standardShape(id)) {
        c = QCursor(*shape);
    } else {
        const QPixmap pm = cursorPixmap(id, devicePixelRatio);
        const int hot = id == tools::CursorId::ArrowPlus ? 0 : 15;
        c = QCursor(pm, hot, hot);
    }
    cursorCache().insert(key, c);
    return c;
}

} // namespace native::ui
