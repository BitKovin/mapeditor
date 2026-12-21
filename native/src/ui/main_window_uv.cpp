// ui/main_window_uv -- MainWindow: the UV mode (BR.6, NetRadiant Custom's UV tool). The faces selected in the viewport get a manipulator on the surface: a drag
// inside shifts the texture, the ring turns it, a corner or edge handle stretches it. The maths is tools/texturing/uv_manip (pure); here the pointer becomes two
// points of the face's plane, every move is a document version computed from the one the drag began on, and the whole drag is one undo step.
#include <QCursor>
#include <QKeyEvent>
#include <QStatusBar>
#include <QToolTip>

#include <algorithm>
#include <cmath>

#include "doc/commands.h"
#include "doc/selection.h"
#include "render/line_vertex.h"
#include "render/picking.h"
#include "render/viewport_window.h"
#include "tools/brush_edit.h"
#include "tools/face_drag.h"
#include "tools/gizmo.h"
#include "tools/resize2d.h"
#include "ui/main_window.h"
#include "ui/view_helpers.h"

namespace native::ui {

namespace tex = tools::tex;

namespace {

constexpr double kHandlePx = 9;       // the grab radius of a corner / edge handle and of the ring
constexpr double kHandleHalfPx = 4;   // the drawn size of a handle
constexpr int kRingSegments = 40;

render::Vec3 asVec(const tools::V3& v) { return {v[0], v[1], v[2]}; }
tools::V3 asV3(const render::Vec3& v) { return {v.x, v.y, v.z}; }

double segmentPx(const QPointF& p, const QPointF& a, const QPointF& b) {
    const QPointF ab = b - a, ap = p - a;
    const double l = ab.x() * ab.x() + ab.y() * ab.y();
    const double t = l > 1e-12 ? std::clamp((ap.x() * ab.x() + ap.y() * ab.y()) / l, 0.0, 1.0) : 0.0;
    return std::hypot(ap.x() - ab.x() * t, ap.y() - ab.y() * t);
}

void addLine(std::vector<render::LineVertex>& out, const render::Vec3& a, const render::Vec3& b, uint32_t rgba) {
    out.push_back({{static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)}, rgba});
    out.push_back({{static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z)}, rgba});
}

// A face seen edge-on cannot be dragged on: the pointer's ray hardly meets its plane.
bool facing(const render::ViewportWindow& vp, const tex::UvPlane& plane) {
    const render::Vec3 n = asVec(plane.normal);
    const bool ortho = render::isOrthoMode(vp.rig().mode());
    const render::Vec3 toEye = ortho ? vp.rig().active().basis().forward * -1.0 : render::normalize(vp.rig().active().eye() - asVec(plane.origin));
    return render::dot(n, toEye) > 0.05;
}

// The radius of the rotate ring: the size of a gizmo, but inside the rectangle of handles.
double ringRadius(const render::ViewportWindow& vp, const tex::UvPlane& plane, const tex::UvBox& box) {
    const auto span = [&](int u0, int v0, int u1, int v1) {
        const auto a = box.handle(plane, u0, v0), b = box.handle(plane, u1, v1);
        return a && b ? render::length(asVec(*b) - asVec(*a)) : 0.0;
    };
    const double inside = 0.35 * std::min(span(-1, 0, 1, 0), span(0, -1, 0, 1));
    return std::min(tools::gizmoLength(vp.rig().active().distanceTo(asVec(box.centre))) * 0.6, inside);
}

render::Vec3 ringPoint(const tex::UvPlane& plane, const tex::UvBox& box, double radius, int i) {
    const double a = i * 2 * 3.14159265358979323846 / kRingSegments;
    return asVec(box.centre) + (asVec(plane.t1) * std::cos(a) + asVec(plane.t2) * std::sin(a)) * radius;
}

// The pixel of a world point; nullopt behind the camera.
std::optional<QPointF> pixelOf(render::ViewportWindow& vp, const render::Vec3& w) {
    if (!render::isOrthoMode(vp.rig().mode()) && render::dot(w - vp.rig().active().eye(), vp.rig().active().basis().forward) <= 0.01) return std::nullopt;
    const tools::Pixel s = screenOf(vp.currentView(), vp.size(), w);
    return QPointF(s.x, s.y);
}

std::optional<tools::V3> onPlane(render::ViewportWindow& vp, const tex::UvPlane& plane, const QPointF& p) {
    const render::Ray ray = rayAt(vp.currentView(), vp.size(), p);
    const render::Vec3 o = asVec(plane.origin), n = asVec(plane.normal);
    const double denom = render::dot(n, ray.dir);
    if (std::abs(denom) < 1e-4) return std::nullopt;
    const double t = render::dot(n, o - ray.origin) / denom;
    if (!render::isOrthoMode(vp.rig().mode()) && t <= 0) return std::nullopt;
    return asV3(ray.origin + ray.dir * t);
}

tex::UvModifiers modifiersOf(uint8_t mods) { return {(mods & actions::kShift) != 0, (mods & actions::kAlt) != 0, (mods & actions::kCtrl) != 0}; }

const char* dragLabel(tex::UvGrabKind kind) {
    return kind == tex::UvGrabKind::Rotate ? "Rotate texture" : kind == tex::UvGrabKind::Scale ? "Scale texture" : "Shift texture";
}

} // namespace

// ---- the mode ---------------------------------------------------------------------------------------------------------------------------

bool MainWindow::startUvMode() {
    if (uv_) return true;
    if (!document_ || transform_ || knife_) return false;
    cancelBox();
    if (clip_) stopClipper();
    stopMeasure();
    if (meshMode()) leaveMeshMode();
    setTool(Tool::Select);
    leaveOrigin();
    updateAltHover(nullptr, std::nullopt, false);
    uv_ = UvState{};
    statusBar()->showMessage(QStringLiteral("UV mode: drag a face to shift its texture, the ring to turn it, a handle to stretch it (U again to leave)"), 6000);
    emit toolLineChanged();
    emit toolChanged();
    setContextsFor(activeViewport());
    refreshGizmos();
    refreshCursorUnderPointer();
    return true;
}

void MainWindow::stopUvMode(const QString& message) {
    if (!uv_) return;
    uvEndDrag(false);
    uv_.reset();
    altCursor_.reset();
    if (!message.isEmpty()) statusBar()->showMessage(message, 3000);
    emit toolLineChanged();
    emit toolChanged();
    setContextsFor(activeViewport());
    refreshGizmos();
    refreshCursorUnderPointer();
}

bool MainWindow::toggleUvMode() {
    if (!uv_) return startUvMode();
    stopUvMode(QStringLiteral("Select tool"));
    return true;
}

std::vector<tex::FaceRef> MainWindow::uvTargets() const {
    if (!document_ || !selection_) return {};
    return tex::faceTargets(*document_, selection_->items());
}

std::optional<tex::FaceRef> MainWindow::uvFace() const {
    if (!uv_) return std::nullopt;
    if (uv_->drag) return uv_->drag->face;
    const std::vector<tex::FaceRef> targets = uvTargets();
    if (targets.empty()) return std::nullopt;
    if (uv_->face && std::find(targets.begin(), targets.end(), *uv_->face) != targets.end()) return uv_->face;
    return targets.front();
}

// The face that carries the manipulator in this viewport: the current one, or (seen edge-on there) another target that faces it.
std::optional<tex::FaceRef> MainWindow::uvFaceIn(render::ViewportWindow* vp) const {
    const auto current = uvFace();
    if (!current || !vp) return current;
    const tex::InfoFn info = textureInfo();
    const auto seen = [&](const tex::FaceRef& f) {
        const auto plane = tex::uvPlaneOf(*document_, f, info);
        return plane && facing(*vp, *plane);
    };
    if (seen(*current)) return current;
    for (const tex::FaceRef& f : uvTargets())
        if (seen(f)) return f;
    return std::nullopt;
}

// ---- one drag ---------------------------------------------------------------------------------------------------------------------------

bool MainWindow::uvBeginDrag(const tex::FaceRef& face, const tex::UvGrab& grab, const tools::V3& from) {
    if (!uv_ || uv_->drag || !document_) return false;
    const tex::InfoFn info = textureInfo();
    const std::vector<tex::FaceRef> group = tex::uvGroup(*document_, face, uvTargets(), info);
    const auto plane = tex::uvPlaneOf(*document_, face, info);
    if (!plane) return false;
    const auto box = tex::uvBox(*document_, *plane, group);
    if (!box) return false;
    uv_->face = face;
    uv_->hover.reset();
    uv_->drag = UvDrag{face, group, *plane, *box, grab, from, document_};
    history_->beginInteraction(dragLabel(grab.kind));
    refreshGizmos();
    return true;
}

bool MainWindow::uvDragTo(const tools::V3& to, const tex::UvModifiers& mods) {
    if (!uv_ || !uv_->drag) return false;
    const UvDrag& d = *uv_->drag;
    std::string readout;
    const tex::Projection next = tex::uvDrag(d.plane, d.box, d.grab, d.from, to, mods, &readout);
    const tex::Projection& was = d.plane.projection;
    const bool unchanged = next.shift == was.shift && next.scale == was.scale && next.rotate == was.rotate;
    std::shared_ptr<const doc::DocumentVersion> after = d.base;
    if (!unchanged) {
        const tools::BrushEdit edit = tex::uvEditGroup(d.base, d.face, d.group, next, textureInfo());
        if (!edit.version && !edit.message.empty()) return false;
        if (edit.version) after = edit.version;   // else: every face is as it began
    }
    if (after != document_) commitEdit(dragLabel(d.grab.kind), after);
    const std::string text = d.group.size() > 1 ? readout + "  (" + std::to_string(d.group.size()) + " faces)" : readout;
    uv_->readout = text;
    statusBar()->showMessage(QString::fromStdString(text), 4000);
    return true;
}

void MainWindow::uvEndDrag(bool cancel) {
    if (!uv_ || !uv_->drag) return;
    const std::shared_ptr<const doc::DocumentVersion> base = uv_->drag->base;
    if (cancel && document_ != base) commitEdit(dragLabel(uv_->drag->grab.kind), base);
    uv_->drag.reset();
    history_->endInteraction();
    if (cancel) statusBar()->showMessage(QStringLiteral("Texture drag cancelled"), 3000);
    QToolTip::hideText();
    refreshGizmos();
}

// ---- the pointer -----------------------------------------------------------------------------------------------------------------------

std::optional<tex::UvGrab> MainWindow::uvHandleAt(render::ViewportWindow* vp, const tex::FaceRef& face, QPointF p) const {
    const tex::InfoFn info = textureInfo();
    const auto plane = tex::uvPlaneOf(*document_, face, info);
    if (!plane || !facing(*vp, *plane)) return std::nullopt;
    const auto box = tex::uvBox(*document_, *plane, tex::uvGroup(*document_, face, uvTargets(), info));
    if (!box) return std::nullopt;
    double best = kHandlePx;
    std::optional<tex::UvGrab> hit;
    for (const int corner : {1, 0}) {   // corners first: they win over the edge handles of a small face
        for (int u = -1; u <= 1; ++u)
            for (int v = -1; v <= 1; ++v) {
                if ((u == 0 && v == 0) || (u != 0 && v != 0) != (corner == 1)) continue;
                const auto w = box->handle(*plane, u, v);
                const auto s = w ? pixelOf(*vp, asVec(*w)) : std::nullopt;
                if (!s) continue;
                const double d = std::hypot(s->x() - p.x(), s->y() - p.y());
                if (d <= best) {
                    best = d;
                    hit = tex::UvGrab{tex::UvGrabKind::Scale, u, v};
                }
            }
        if (hit) return hit;
    }
    const double radius = ringRadius(*vp, *plane, *box);
    for (int i = 0; i < kRingSegments; ++i) {
        const auto a = pixelOf(*vp, ringPoint(*plane, *box, radius, i)), b = pixelOf(*vp, ringPoint(*plane, *box, radius, i + 1));
        if (a && b && segmentPx(p, *a, *b) <= kHandlePx * 0.7) return tex::UvGrab{tex::UvGrabKind::Rotate, 0, 0};
    }
    return std::nullopt;
}

// The face a press means: one of the selection's (hidden sides too, BR.1), else whatever is under the pointer.
std::optional<tex::FaceRef> MainWindow::uvFaceUnder(render::ViewportWindow* vp, QPointF p) const {
    const auto refOf = [](const std::optional<AltFaceTarget>& t) -> std::optional<tex::FaceRef> {
        if (!t || !t->face) return std::nullopt;
        return tex::FaceRef{t->face->entityId, t->face->brushId, t->face->faceId};
    };
    if (auto mine = refOf(altFaceAt(vp, p))) return mine;
    if (!picker_) return std::nullopt;
    const auto hit = picker_->pick(rayAt(vp->currentView(), vp->size(), p), pickOptions());
    return hit ? refOf(altFaceFromHit(*hit)) : std::nullopt;
}

void MainWindow::uvHoverAt(size_t index, render::ViewportWindow* vp, QPointF p) {
    std::optional<tools::CursorId> cursor;
    std::optional<tex::FaceRef> hover;
    const auto current = uvFaceIn(vp);
    const auto handle = current ? uvHandleAt(vp, *current, p) : std::nullopt;
    if (handle) {   // on a handle: the manipulator stays on its face
        uv_->face = current;
        if (handle->kind == tex::UvGrabKind::Rotate) cursor = tools::CursorId::Rotate;
        else {
            const tex::InfoFn info = textureInfo();
            const auto plane = tex::uvPlaneOf(*document_, *current, info);
            const auto box = plane ? tex::uvBox(*document_, *plane, tex::uvGroup(*document_, *current, uvTargets(), info)) : std::nullopt;
            const auto w = box ? box->handle(*plane, handle->u, handle->v) : std::nullopt;
            const auto a = box ? pixelOf(*vp, asVec(box->centre)) : std::nullopt, b = w ? pixelOf(*vp, asVec(*w)) : std::nullopt;
            const auto kind = a && b ? tools::resizeCursorFor(b->x() - a->x(), b->y() - a->y()) : std::nullopt;
            cursor = kind ? tools::cursorOf(*kind) : tools::CursorId::Scale;
        }
    } else if (const auto under = uvFaceUnder(vp, p)) {
        hover = under;
        cursor = tools::CursorId::Move;
        const std::vector<tex::FaceRef> targets = uvTargets();
        if (std::find(targets.begin(), targets.end(), *under) != targets.end()) uv_->face = under;
    }
    const bool changed = uv_->hover != hover || uv_->hoverPanel != index || uv_->shown != uvFace();
    uv_->hover = hover;
    uv_->hoverPanel = index;
    uv_->shown = uvFace();
    altCursor_ = cursor;
    refreshCursor(vp, p);
    if (changed) refreshGizmos();
}

bool MainWindow::uvMouse(size_t index, const actions::InputEvent& e) {
    using Type = actions::InputEvent::Type;
    if (!uv_ || transform_ || index >= panels_.size() || !panels_[index].window) return false;
    render::ViewportWindow* vp = panels_[index].window;
    const QPointF p(e.x, e.y);
    if (uv_->drag) {
        if (e.type == Type::MouseMove) {
            if (e.buttonsKnown && !(e.buttons & 1)) {   // the release was lost
                uvEndDrag(false);
                return true;
            }
            if (const auto to = onPlane(*vp, uv_->drag->plane, p); to && uvDragTo(*to, modifiersOf(e.mods)))
                QToolTip::showText(QCursor::pos(), QString::fromStdString(uv_->readout), this);
            return true;
        }
        if (e.type == Type::MouseRelease && e.button == 1) {
            uvEndDrag(false);
            return true;
        }
        return true;   // nothing else starts while a drag runs
    }
    if (e.type == Type::MouseMove) {
        if (router_.holding() || (e.buttonsKnown && e.buttons != 0)) return false;   // a camera drag owns the move
        uvHoverAt(index, vp, p);
        return false;
    }
    if (e.type != Type::MousePress || e.button != 1) return false;

    const bool ctrl = (e.mods & actions::kCtrl) != 0, shift = (e.mods & actions::kShift) != 0;
    if (const auto current = uvFaceIn(vp)) {   // a handle takes the press with any modifiers
        if (const auto grab = uvHandleAt(vp, *current, p)) {
            const auto plane = tex::uvPlaneOf(*document_, *current, textureInfo());
            const auto from = plane ? onPlane(*vp, *plane, p) : std::nullopt;
            if (from) uvBeginDrag(*current, *grab, *from);
            return true;
        }
    }
    const auto under = uvFaceUnder(vp, p);
    if (!under) return false;   // empty space: the select tool's click
    const doc::SelRef ref = doc::SelRef::face(under->entityId, under->brushId, under->faceId);
    if (ctrl && shift) {
        applyBrushEdit(tex::applyTexture(document_, {ref}, activeTexture_, textureInfo()));
        return true;
    }
    if (ctrl) {
        uvPickTexture(*under);
        return true;
    }
    if (shift) return false;   // the select tool adds / removes the face
    const std::vector<tex::FaceRef> targets = uvTargets();
    if (std::find(targets.begin(), targets.end(), *under) == targets.end()) {
        selection_->select(ref);
        refreshOutline();
    }
    uv_->face = under;
    const auto plane = tex::uvPlaneOf(*document_, *under, textureInfo());
    if (const auto from = plane && facing(*vp, *plane) ? onPlane(*vp, *plane, p) : std::nullopt) uvBeginDrag(*under, {tex::UvGrabKind::Shift, 0, 0}, *from);
    else refreshGizmos();
    return true;
}

bool MainWindow::uvPickTexture(const tex::FaceRef& face) {
    const auto t = document_ ? tex::liftMaterial(*document_, face) : std::nullopt;
    if (!t || t->empty()) return false;
    activeTexture_ = *t;
    statusBar()->showMessage(QString::fromStdString("Active texture: " + *t), 4000);
    return true;
}

// Escape gives a running drag up; every other key waits for the drag to end.
bool MainWindow::uvKey(const QKeyEvent& e, bool press) {
    if (!uv_ || !uv_->drag) return false;
    if (press && e.key() == Qt::Key_Escape) uvEndDrag(true);
    return true;
}

// ---- the lines --------------------------------------------------------------------------------------------------------------------------

std::vector<render::LineVertex> MainWindow::uvLines(size_t index) const {
    std::vector<render::LineVertex> out;
    if (!uv_ || !document_ || index >= panels_.size() || !panels_[index].window) return out;
    render::ViewportWindow* vp = panels_[index].window;
    const tex::InfoFn info = textureInfo();
    const uint32_t frame = render::packColor(1.0f, 0.55f, 0.1f, 1.0f), hovered = render::packColor(1.0f, 0.85f, 0.4f, 1.0f);
    if (uv_->hover && uv_->hoverPanel == index && !uv_->drag) {   // the face a press would take
        const core::Brush* b = tex::findBrushOf(*document_, *uv_->hover);
        const core::BrushFace* f = tex::findFace(*document_, *uv_->hover);
        if (b && f)
            for (size_t i = 0; i < f->loop.size(); ++i) {
                const core::Vec3 a = b->vertices[f->loop[i]], c = b->vertices[f->loop[(i + 1) % f->loop.size()]];
                addLine(out, {a.x, a.y, a.z}, {c.x, c.y, c.z}, hovered);
            }
    }
    const auto face = uvFaceIn(vp);
    if (!face) return out;
    const auto plane = tex::uvPlaneOf(*document_, *face, info);
    if (!plane) return out;
    // during a drag the rectangle stays where the drag began
    const auto box = uv_->drag ? std::optional<tex::UvBox>(uv_->drag->box) : tex::uvBox(*document_, *plane, tex::uvGroup(*document_, *face, uvTargets(), info));
    const tex::UvPlane& on = uv_->drag ? uv_->drag->plane : *plane;
    if (!box) return out;
    const auto corner = [&](int u, int v) { return box->handle(on, u, v); };
    const int ring[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (int i = 0; i < 4; ++i) {
        const auto a = corner(ring[i][0], ring[i][1]), b = corner(ring[(i + 1) % 4][0], ring[(i + 1) % 4][1]);
        if (a && b) addLine(out, asVec(*a), asVec(*b), frame);
    }
    const render::CameraBasis basis = vp->rig().active().basis();
    for (int u = -1; u <= 1; ++u)
        for (int v = -1; v <= 1; ++v) {
            if (u == 0 && v == 0) continue;
            const auto w = corner(u, v);
            if (!w) continue;
            const render::Vec3 c = asVec(*w);
            const double half = kHandleHalfPx * tools::metresPerPixelAt(vp->rig().active().distanceTo(c), vp->rig().active().fovY, std::max(1, vp->height()));
            const render::Vec3 r = basis.right * half, t = basis.up * half;
            addLine(out, c - r - t, c + r - t, frame);
            addLine(out, c + r - t, c + r + t, frame);
            addLine(out, c + r + t, c - r + t, frame);
            addLine(out, c - r + t, c - r - t, frame);
        }
    const double radius = ringRadius(*vp, on, *box);
    for (int i = 0; i < kRingSegments; ++i) addLine(out, ringPoint(on, *box, radius, i), ringPoint(on, *box, radius, i + 1), frame);
    return out;
}

} // namespace native::ui
