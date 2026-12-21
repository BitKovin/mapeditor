// ui/main_window_cursor -- MainWindow: the cursor over a viewport always says what a click will do (DX.1). refreshCursor builds the tools::CursorState of the
// viewport (cursorStateFor), asks tools::cursorFor for the id and sets it on the window -- never while a right / middle drag holds the pointer (the window hides
// the cursor itself then, render/viewport_window.cpp). Every mouse event goes through it (routeViewportEvent); the tool changes, the transform start and end, the
// clipper / measure / knife and the busy counter call refreshCursorUnderPointer.
#include <QCursor>
#include <QMouseEvent>

#include <cmath>

#include "render/viewport_window.h"
#include "tools/cursor_rule.h"
#include "tools/gizmo.h"
#include "tools/gizmo_overlay.h"
#include "tools/resize2d.h"
#include "ui/cursors.h"
#include "ui/main_window.h"
#include "ui/transform_session.h"
#include "ui/view_helpers.h"

namespace native::ui {

namespace {

constexpr double kResizeHitPx = 10;   // the grab radius of a resize handle (the same as the drag in main_window_facedrag.cpp)

render::Vec3 asVec(const tools::V3& v) { return {v[0], v[1], v[2]}; }

} // namespace

// The state behind the cursor of `viewport` at `p` (logical pixels of the window; nullopt = the pointer is not over it): the running transform of this viewport,
// the Alt face hover, the gizmo and handle hovers and the pickable check. Public so a test can check it without a window; refreshCursor uses it.
tools::CursorState MainWindow::cursorStateFor(render::ViewportWindow* vp, std::optional<QPointF> p) {
    tools::CursorState s;
    s.tool = tool_ == Tool::Box ? tools::CursorState::Tool::Box : tool_ == Tool::Decal ? tools::CursorState::Tool::Decal : tools::CursorState::Tool::Select;
    s.clipper = clip_.has_value();
    s.measure = measure_.has_value();
    s.knife = knife_.has_value();
    s.altHover = altCursor_;
    s.busy = busy();
    if (transform_ && (!vp || transform_->viewport == vp)) {   // the running transform of this viewport
        const TransformSession& t = *transform_;
        if (t.mesh.active) {
            s.op = tools::CursorState::Op::Mesh;
        } else if (t.face.active) {
            s.op = tools::CursorState::Op::FaceDrag;
            if (vp) {   // the face normal on the screen decides the resize cursor
                const render::ViewState view = vp->currentView();
                const QSizeF size = vp->size();
                const double len = tools::gizmoLength(vp->rig().active().distanceTo(t.pivot));
                const tools::Pixel a = screenOf(view, size, t.pivot);
                const tools::Pixel b = screenOf(view, size, t.pivot + t.face.dir * len);
                s.opDirection = tools::resizeCursorFor(b.x - a.x, b.y - a.y);
            }
        } else if (t.resize.active) {
            s.op = tools::CursorState::Op::Resize;
            s.opDirection = tools::resizeCursorOfHandle(t.resize.h, t.resize.v);
        } else if (t.angle.active) {
            s.op = tools::CursorState::Op::Angle;
        } else {
            switch (t.kind) {
                case tools::ModalKind::Rotate: s.op = tools::CursorState::Op::Rotate; break;
                case tools::ModalKind::Scale: s.op = tools::CursorState::Op::Scale; break;
                default: s.op = tools::CursorState::Op::Move; break;   // Grab and the mesh drags that are none of the above
            }
        }
    }
    if (vp && gizmoHover_.axis >= 0 && gizmoHover_.panel == panelIndexOf(vp)) {   // a gizmo handle under the pointer
        const GizmoTarget g = gizmoTarget(vp);
        if (g.valid) {
            switch (g.mode) {
                case render::GizmoMode::Move: s.gizmoHover = tools::CursorState::Gizmo::Move; break;
                case render::GizmoMode::Rotate: s.gizmoHover = tools::CursorState::Gizmo::Rotate; break;
                case render::GizmoMode::Scale: s.gizmoHover = tools::CursorState::Gizmo::Scale; break;
            }
        }
    }
    if (vp && p && !transform_ && tool_ == Tool::Select) {   // the face arrow or a 2D resize handle under the pointer
        const render::ViewState view = vp->currentView();
        const QSizeF size = vp->size();
        const render::Ray ray = rayAt(view, size, *p);
        std::optional<FaceHandle> h = faceHandle();
        if (h) {
            const double len = tools::gizmoLength(vp->rig().active().distanceTo(h->pivot));
            if (tools::hitDir(ray, h->pivot, h->dir, len * 1.15, len * 0.07)) {
                const tools::Pixel a = screenOf(view, size, h->pivot);
                const tools::Pixel b = screenOf(view, size, h->pivot + h->dir * len);
                s.handleHover = tools::resizeCursorFor(b.x - a.x, b.y - a.y);
            }
        }
        if (!s.handleHover) {
            if (const auto info = resizeInfo(vp)) {
                const std::vector<tools::Handle2D> handles = tools::handles2D(info->min, info->max, info->right, info->up);
                const tools::Handle2D* best = nullptr;
                double bestD = kResizeHitPx;
                for (const tools::Handle2D& hd : handles) {
                    const tools::Pixel sp = screenOf(view, size, asVec(hd.pos));
                    const double d = std::hypot(sp.x - p->x(), sp.y - p->y());
                    if (d <= bestD) {
                        bestD = d;
                        best = &hd;
                    }
                }
                if (best) s.handleHover = tools::resizeCursorOfHandle(best->h, best->v);
            }
        }
        if (!s.handleHover && !meshMode() && picker_) {   // something pickable under the pointer: re-pick only after the pointer moved 3 px
            if (std::hypot(p->x() - cursorPickAt_.x(), p->y() - cursorPickAt_.y()) >= 3.0) {
                cursorPickHit_ = picker_->pick(ray, pickOptions()).has_value();
                cursorPickAt_ = *p;
            }
            s.overSelectable = cursorPickHit_;
        }
    }
    return s;
}

void MainWindow::refreshCursor(render::ViewportWindow* vp, std::optional<QPointF> p) {
    if (!vp || vp->pointerGrabbed()) return;   // a right / middle drag owns the pointer and hides the cursor itself
    if (cursorWindow_ && cursorWindow_ != vp) {   // the pointer moved to another viewport: the old one goes back to its own cursor
        cursorWindow_->unsetCursor();
        cursorShown_.reset();
        cursorPickAt_ = QPointF(-1e9, -1e9);   // the pickable check of the old window says nothing about this one
    }
    const tools::CursorId id = pipette_ ? tools::CursorId::Crosshair : tools::cursorFor(cursorStateFor(vp, p));
    if (cursorShown_ && *cursorShown_ == id && cursorWindow_ == vp) return;
    cursorWindow_ = vp;
    cursorShown_ = id;
    if (id == tools::CursorId::Arrow) vp->unsetCursor();
    else vp->setCursor(ui::cursorFor(id, vp->devicePixelRatio()));
}

void MainWindow::refreshCursorUnderPointer() {
    render::ViewportWindow* vp = viewportUnderCursor();
    if (!vp) return;
    refreshCursor(vp, QPointF(vp->mapFromGlobal(QCursor::pos())));
}

} // namespace native::ui
