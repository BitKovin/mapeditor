// ui/main_window_facedrag -- MainWindow: dragging one face along its normal and the 2D resize handles of an orthographic view (T11.2c).
// The geometry is tools/face_drag and tools/resize2d (pure); here the pointer becomes a distance / a pair of pixel offsets, every move is a document version computed from the
// version the drag began on, and the whole drag is one undo step (the same session machinery as the gizmo, ui/main_window_transform.cpp).
#include <QCursor>
#include <QStatusBar>

#include <algorithm>
#include <cmath>

#include "doc/commands.h"
#include "doc/edit.h"
#include "doc/selection.h"
#include "render/line_vertex.h"
#include "render/picking.h"
#include "render/viewport_window.h"
#include "tools/brush_edit.h"
#include "tools/face_drag.h"
#include "tools/gizmo.h"
#include "tools/gizmo_overlay.h"
#include "tools/status_text.h"
#include "ui/main_window.h"
#include "ui/transform_session.h"
#include "ui/view_helpers.h"

namespace native::ui {

namespace {

constexpr double kResizeHitPx = 10;   // the grab radius of a resize handle
constexpr double kHandleHalfPx = 4;   // the drawn size of a resize handle

void addLine(std::vector<render::LineVertex>& out, const render::Vec3& a, const render::Vec3& b, uint32_t rgba) {
    out.push_back({{static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)}, rgba});
    out.push_back({{static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z)}, rgba});
}

render::Vec3 asVec(const tools::V3& v) { return {v[0], v[1], v[2]}; }
tools::V3 asV3(const render::Vec3& v) { return {v.x, v.y, v.z}; }

const core::Brush* findBrush(const doc::DocumentVersion& d, const std::string& entityId, const std::string& brushId) {
    const int ei = d.findEntity(entityId);
    if (ei < 0) return nullptr;
    const int bi = d.findBrush(entityId, brushId);
    if (bi < 0) return nullptr;
    return &d.entities[static_cast<size_t>(ei)]->brushes[static_cast<size_t>(bi)]->brush;
}

// The outward normal and the centre of one face; false when the face is gone.
bool faceFrame(const core::Brush& b, uint32_t faceId, render::Vec3& pivot, render::Vec3& dir) {
    for (const core::BrushFace& f : b.faces) {
        if (f.id != faceId || f.loop.size() < 3) continue;
        core::Vec3 c{0, 0, 0};
        for (uint32_t i : f.loop) c = c + b.vertices[i];
        c = c * (1.0 / static_cast<double>(f.loop.size()));
        const core::Vec3 n = b.faceNormal(f);
        pivot = {c.x, c.y, c.z};
        dir = {n.x, n.y, n.z};
        return true;
    }
    return false;
}

// The common handle of several faces: the average of their centres and their one normal; false when one is gone or the normals differ.
bool facesFrame(const doc::DocumentVersion& d, const std::vector<doc::SelRef>& faces, render::Vec3& pivot, render::Vec3& dir) {
    render::Vec3 sum{0, 0, 0};
    for (size_t i = 0; i < faces.size(); ++i) {
        const core::Brush* b = findBrush(d, faces[i].entityId, faces[i].brushId);
        render::Vec3 c, n;
        if (!b || !faces[i].faceId || !faceFrame(*b, *faces[i].faceId, c, n)) return false;
        if (i == 0) dir = n;
        else if (render::length(n - dir) > 1e-4) return false;
        sum = sum + c;
    }
    if (faces.empty()) return false;
    pivot = sum * (1.0 / static_cast<double>(faces.size()));
    return true;
}

render::Vec3 axisVec(const tools::ScreenAxis& a) {
    render::Vec3 v{0, 0, 0};
    (a.axis == 0 ? v.x : a.axis == 1 ? v.y : v.z) = a.sign;
    return v;
}

} // namespace

// ---- the handles ------------------------------------------------------------------------------------------------------------------------

std::optional<MainWindow::FaceHandle> MainWindow::faceHandle() const {
    if (!document_ || !selection_ || transform_ || tool_ != Tool::Select || box_ || knife_ || clip_ || uv_ || meshMode()) return std::nullopt;
    const std::vector<doc::SelRef>& items = selection_->items();
    if (items.empty() || !std::all_of(items.begin(), items.end(), [](const doc::SelRef& s) { return s.isFace() && s.instancePath.empty(); })) return std::nullopt;
    FaceHandle h;
    h.entityId = items[0].entityId;
    h.brushId = items[0].brushId;
    h.faceId = *items[0].faceId;
    h.faces = items;
    if (!facesFrame(*document_, h.faces, h.pivot, h.dir)) return std::nullopt;   // several faces: only with one common normal
    return h;
}

MainWindow::AltFaceTarget MainWindow::altFaceFromHit(const render::PickHit& hit) const {
    AltFaceTarget target;
    if (!document_) return target;
    if (!hit.instance.empty()) {
        target.refusal = tools::altFaceRefusal(false, true, false);
    } else if (hit.pointEntity) {
        target.refusal = tools::altFaceRefusal(true, false, false);
    } else if (hit.brushId.empty() || !hit.faceId) {
        target.refusal = tools::altFaceRefusal(false, false, false);
    } else {
        const core::Brush* b = findBrush(*document_, hit.entityId, hit.brushId);
        FaceHandle f;
        if (!b) target.refusal = tools::altFaceRefusal(false, false, false);
        else if (!faceFrame(*b, *hit.faceId, f.pivot, f.dir)) target.refusal = tools::altFaceRefusal(false, false, false);
        else {
            f.entityId = hit.entityId;
            f.brushId = hit.brushId;
            f.faceId = *hit.faceId;
            target.face = f;
        }
    }
    return target;
}

std::optional<MainWindow::AltFaceTarget> MainWindow::altFaceOfSelection(const core::Vec3& origin, const core::Vec3& dir, const tools::ScreenOfPoint& screen,
                                                                      double px, double py) const {
    if (!document_ || !selection_) return std::nullopt;
    const std::vector<tools::SelectedBrush> selected = tools::selectedBrushes(*document_, selection_->items());
    if (selected.empty()) return std::nullopt;
    std::vector<const core::Brush*> brushes;
    brushes.reserve(selected.size());
    for (const tools::SelectedBrush& s : selected) brushes.push_back(&s.brush());
    AltFaceTarget target;
    const auto pick = tools::pickAltFace(brushes, origin, dir, screen, px, py, prefs_.altPickRadius);
    if (!pick) return target;
    FaceHandle h;
    h.entityId = selected[pick->brush].entityId;
    h.brushId = brushes[pick->brush]->id;
    h.faceId = pick->faceId;
    if (faceFrame(*brushes[pick->brush], h.faceId, h.pivot, h.dir)) target.face = h;
    return target;
}

std::optional<MainWindow::AltFaceTarget> MainWindow::altFaceAt(render::ViewportWindow* vp, QPointF p) const {
    const render::ViewState view = vp->currentView();
    const QSizeF size = vp->size();
    const render::Ray ray = rayAt(view, size, p);
    const bool ortho = render::isOrthoMode(vp->rig().mode());
    const render::CameraBasis basis = vp->rig().active().basis();
    const render::Vec3 eye = vp->rig().active().eye();
    const tools::ScreenOfPoint screen = [&](const core::Vec3& w) -> std::optional<std::array<double, 2>> {
        const render::Vec3 r{w.x, w.y, w.z};
        if (!ortho && render::dot(r - eye, basis.forward) <= 0.01) return std::nullopt;
        const tools::Pixel s = screenOf(view, size, r);
        return std::array<double, 2>{s.x, s.y};
    };
    if (auto mine = altFaceOfSelection({ray.origin.x, ray.origin.y, ray.origin.z}, {ray.dir.x, ray.dir.y, ray.dir.z}, screen, p.x(), p.y())) return mine;
    if (!picker_) return std::nullopt;
    const auto hit = picker_->pick(ray, pickOptions());
    if (!hit) return std::nullopt;
    return altFaceFromHit(*hit);
}

void MainWindow::updateAltHover(render::ViewportWindow* vp, std::optional<QPointF> p, bool altHeld) {
    const auto clearHover = [&] {
        altHover_.reset();
        if (altCursor_) {   // DX.1: the hover asked for a cursor; recompute what the window shows without it
            altCursor_.reset();
            if (render::ViewportWindow* w = cursorWindow_) refreshCursor(w, std::nullopt);
        }
        if (!altHoverMessage_.empty()) {
            if (statusBar()->currentMessage() == QString::fromStdString(altHoverMessage_)) statusBar()->showMessage(QString());
            altHoverMessage_.clear();
        }
    };
    if (uv_) return;   // the UV mode has its own hover and cursor (main_window_uv.cpp)
    const bool boxPick = tool_ == Tool::Box;   // BR.3: any face, to extrude it
    const bool blocked = !altHeld || !vp || !p || (tool_ != Tool::Select && !boxPick) || meshMode() || transform_ || box_ || knife_ || clip_ || measure_ || router_.holding();
    if (blocked) {
        const bool had = altHover_.has_value();
        clearHover();
        if (had) refreshGizmos();
        return;
    }
    AltFaceTarget target;
    if (boxPick) {
        if (const auto hit = picker_ ? picker_->pick(rayAt(vp->currentView(), vp->size(), *p), pickOptions()) : std::nullopt) target = altFaceFromHit(*hit);
    } else {
        target = altFaceAt(vp, *p).value_or(AltFaceTarget{});
    }
    if (target.face) {   // a face can be dragged: the outline, the resize cursor and the hint
        const size_t index = panelIndexOf(vp);
        const bool same = altHover_ && altHover_->panel == index && altHover_->face.entityId == target.face->entityId &&
                          altHover_->face.brushId == target.face->brushId && altHover_->face.faceId == target.face->faceId;
        altHover_ = AltHover{index, *target.face};
        const render::ViewState view = vp->currentView();
        const QSizeF size = vp->size();
        const double len = tools::gizmoLength(vp->rig().active().distanceTo(target.face->pivot));
        const tools::Pixel a = screenOf(view, size, target.face->pivot);
        const tools::Pixel b = screenOf(view, size, target.face->pivot + target.face->dir * len);
        const auto kind = tools::resizeCursorFor(b.x - a.x, b.y - a.y);
        altCursor_ = kind ? tools::cursorOf(*kind) : tools::CursorId::Move;   // nullopt (the face looks straight at the camera): the move cursor
        refreshCursor(vp, p);
        const std::string direction = tools::faceDirectionLabel(target.face->dir.x, target.face->dir.y, target.face->dir.z);
        const std::string text = boxPick ? "Alt + drag to extrude the " + direction + " face" : tools::altFaceHint(direction);
        statusBar()->showMessage(QString::fromStdString(text));
        altHoverMessage_ = text;
        if (!same) refreshGizmos();
    } else if (!target.refusal.empty()) {   // a refusal: the forbidden cursor and the reason
        const bool had = altHover_.has_value();
        clearHover();
        altCursor_ = tools::CursorId::Forbidden;
        refreshCursor(vp, p);
        statusBar()->showMessage(QString::fromStdString(target.refusal));
        altHoverMessage_ = target.refusal;
        if (had) refreshGizmos();
    } else {   // nothing under the pointer, or nothing of the selection near it
        const bool had = altHover_.has_value();
        clearHover();
        const bool limited = !boxPick && document_ && selection_ && !tools::selectedBrushes(*document_, selection_->items()).empty();
        const char* text = limited ? "Alt: faces of the selection only - point at one, or just beside the brush for a hidden side"
                                   : "Alt + drag a brush face to resize the brush";
        statusBar()->showMessage(QString::fromLatin1(text));
        altHoverMessage_ = text;
        if (had) refreshGizmos();
    }
}

std::vector<render::LineVertex> MainWindow::altHoverLines(size_t index) const {
    std::vector<render::LineVertex> out;
    if (!altHover_ || altHover_->panel != index || !document_ || index >= panels_.size() || !panels_[index].window) return out;
    const core::Brush* b = findBrush(*document_, altHover_->face.entityId, altHover_->face.brushId);
    if (!b) return out;
    const core::BrushFace* face = nullptr;
    for (const core::BrushFace& f : b->faces)
        if (f.id == altHover_->face.faceId) face = &f;
    if (!face || face->loop.size() < 3) return out;
    std::vector<render::Vec3> polygon;
    polygon.reserve(face->loop.size());
    for (uint32_t i : face->loop) polygon.push_back({b->vertices[i].x, b->vertices[i].y, b->vertices[i].z});
    render::Vec3 pivot, dir;
    if (!faceFrame(*b, altHover_->face.faceId, pivot, dir)) return out;
    const double len = tools::gizmoLength(panels_[index].window->rig().active().distanceTo(pivot));
    return tools::faceHoverLines(polygon, pivot, dir, len, render::packColor(1.0f, 0.55f, 0.1f, 1.0f));
}

std::optional<MainWindow::ResizeInfo> MainWindow::resizeInfo(const render::ViewportWindow* vp) const {
    if (!document_ || !selection_ || !vp || transform_ || tool_ != Tool::Select || box_ || knife_ || clip_ || uv_ || meshMode()) return std::nullopt;
    if (!render::isOrthoMode(vp->rig().mode()) || faceHandle()) return std::nullopt;
    for (const doc::SelRef& s : selection_->items())
        if (s.isFace()) return std::nullopt;
    const auto* cam = dynamic_cast<const render::OrthoCamera*>(&vp->rig().active());
    if (!cam) return std::nullopt;
    ResizeInfo r;
    if (!tools::selectionBounds(*document_, selection_->items(), r.min, r.max)) return std::nullopt;
    const render::CameraBasis b = vp->rig().active().basis();
    r.right = tools::screenAxis(asV3(b.right));
    r.up = tools::screenAxis(asV3(b.up));
    if (r.right.axis == r.up.axis) return std::nullopt;
    r.metresPerPixel = cam->metresPerPixel(std::max(1, vp->height()));
    return r;
}

// ---- starting ---------------------------------------------------------------------------------------------------------------------------

bool MainWindow::beginFaceDrag(render::ViewportWindow* vp, QPointF p, bool alt) {
    if (transform_ || !document_ || !vp || tool_ != Tool::Select || box_ || knife_ || clip_ || uv_ || meshMode()) return false;
    const size_t index = panelIndexOf(vp);
    if (index >= panels_.size()) return false;
    const render::ViewState view = vp->currentView();
    const render::Ray ray = rayAt(view, vp->size(), p);
    std::optional<FaceHandle> h;
    if (alt) {   // Alt + left button: that face is dragged (brushes selected: one of theirs, BR.1; else the face under the pointer)
        const std::optional<AltFaceTarget> found = altFaceAt(vp, p);
        if (!found) return false;
        const AltFaceTarget& target = *found;
        if (!target.refusal.empty()) {   // the click gets the reason in the status bar
            statusBar()->showMessage(QString::fromStdString(target.refusal), 4000);
            return false;
        }
        if (!target.face) return false;
        h = *target.face;
        h->faces = {doc::SelRef::face(h->entityId, h->brushId, h->faceId)};
        // one of several selected faces with a common normal: they are all dragged (PG.3)
        const std::optional<FaceHandle> group = faceHandle();
        const bool inGroup = group && group->faces.size() > 1 && std::find(group->faces.begin(), group->faces.end(), h->faces.front()) != group->faces.end();
        if (inGroup) h->faces = group->faces;
        // selected brushes stay selected (the next Alt still looks at them); a face selection, or none, becomes this face
        const bool facesOnly = std::all_of(selection_->items().begin(), selection_->items().end(), [](const doc::SelRef& s) { return s.isFace(); });
        if (facesOnly && !inGroup) {
            selection_->select(doc::SelRef::face(target.face->entityId, target.face->brushId, target.face->faceId));
            refreshOutline();
        }
    } else {
        h = faceHandle();
        if (h) {
            const double len = tools::gizmoLength(vp->rig().active().distanceTo(h->pivot));
            if (!tools::hitDir(ray, h->pivot, h->dir, len * 1.15, len * 0.07)) return false;
        }
    }
    if (!h) return false;
    const auto start = tools::lineDistance(ray, h->pivot, h->dir);
    if (!start) return false;
    auto t = std::make_unique<TransformSession>();
    t->source = TransformSession::Source::Gizmo;
    t->kind = tools::ModalKind::Grab;
    t->viewport = vp;
    t->panelIndex = index;
    t->base = document_;
    t->selection = selection_->items();
    t->pivot = h->pivot;
    t->mouse0 = t->mouse = p;
    t->startT = *start;
    t->label = alt ? "Resize brush" : "Drag face";
    t->face.active = true;
    t->face.entityId = h->entityId;
    t->face.brushId = h->brushId;
    t->face.faceId = h->faceId;
    t->face.faces = h->faces;
    t->face.dir = h->dir;
    history_->beginInteraction(t->label);
    transform_ = std::move(t);
    refreshGizmos();
    const size_t count = transform_->face.faces.size();
    statusBar()->showMessage(count > 1 ? QStringLiteral("Drag %1 faces along their normal; type a distance").arg(count) : QStringLiteral("Drag the face along its normal; type a distance"), 4000);
    updateAltHover(nullptr, std::nullopt, false);   // the drag owns the pointer now: the preview goes away
    return true;
}

bool MainWindow::beginResizeDrag(render::ViewportWindow* vp, QPointF p) {
    if (transform_ || !vp) return false;
    const auto info = resizeInfo(vp);
    if (!info) return false;
    const size_t index = panelIndexOf(vp);
    if (index >= panels_.size()) return false;
    const render::ViewState view = vp->currentView();
    const QSizeF size = vp->size();
    const tools::Handle2D* best = nullptr;
    double bestD = kResizeHitPx;
    const std::vector<tools::Handle2D> handles = tools::handles2D(info->min, info->max, info->right, info->up);
    for (const tools::Handle2D& h : handles) {
        const tools::Pixel s = screenOf(view, size, asVec(h.pos));
        const double d = std::hypot(s.x - p.x(), s.y - p.y());
        if (d <= bestD) {
            bestD = d;
            best = &h;
        }
    }
    if (!best) return false;
    auto t = std::make_unique<TransformSession>();
    t->source = TransformSession::Source::Gizmo;
    t->kind = tools::ModalKind::Grab;
    t->viewport = vp;
    t->panelIndex = index;
    t->base = document_;
    t->selection = transformSelection();
    t->mouse0 = t->mouse = p;
    t->label = "Resize";
    t->resize.active = true;
    t->resize.min = info->min;
    t->resize.max = info->max;
    t->resize.right = info->right;
    t->resize.up = info->up;
    t->resize.h = best->h;
    t->resize.v = best->v;
    t->resize.metresPerPixel = info->metresPerPixel;
    t->resize.width = info->max[static_cast<size_t>(info->right.axis)] - info->min[static_cast<size_t>(info->right.axis)];
    t->resize.height = info->max[static_cast<size_t>(info->up.axis)] - info->min[static_cast<size_t>(info->up.axis)];
    history_->beginInteraction(t->label);
    transform_ = std::move(t);
    refreshGizmos();
    return true;
}

// ---- running ----------------------------------------------------------------------------------------------------------------------------

void MainWindow::updateFaceDrag(TransformSession& t) {
    render::ViewportWindow* vp = t.viewport;
    const render::Ray ray = rayAt(vp->currentView(), vp->size(), t.mouse);
    const std::optional<double> typed = tools::typedValue(t.typed);
    double dist = 0;
    if (typed) {
        dist = *typed;
    } else {
        const auto along = tools::lineDistance(ray, t.pivot, t.face.dir);
        if (!along) return;
        const double step = render::snapStep(vp->rig().settings());
        dist = *along - t.startT;
        if (step > 0) dist = std::round(dist / step) * step;
    }
    t.value = dist;
    const tools::FaceDragEdit r = tools::dragFacesEdit(t.base, t.face.faces, dist);
    if (!r.version) {   // the last good version stays, for every face
        statusBar()->showMessage(QString::fromStdString("Drag face: " + r.error));
        return;
    }
    if (r.version != document_) history_->commit({t.label, document_, r.version});
    refreshGizmos();
    showTransformStatus();
}

void MainWindow::updateResize(TransformSession& t) {
    render::ViewportWindow* vp = t.viewport;
    const ResizeSession& r = t.resize;
    const auto metres = tools::pixelsToMetres(t.mouse.x() - t.mouse0.x(), t.mouse.y() - t.mouse0.y(), r.metresPerPixel);
    const double step = render::snapStep(vp->rig().settings());
    const tools::Affine map = tools::resizeMap(r.min, r.max, r.right, r.up, r.h, r.v, metres[0], metres[1], step);
    const tools::V3 lo = map(r.min), hi = map(r.max);
    t.resize.width = std::fabs(hi[static_cast<size_t>(r.right.axis)] - lo[static_cast<size_t>(r.right.axis)]);
    t.resize.height = std::fabs(hi[static_cast<size_t>(r.up.axis)] - lo[static_cast<size_t>(r.up.axis)]);
    const auto after = tools::transformSelections(t.base, t.selection, map, false, uvLock_, entityDefinitions());
    if (!after) return;   // a brush that would not be valid: the last good version stays
    if (after != document_) history_->commit({t.label, document_, after});
    refreshGizmos();
    showTransformStatus();
}

// ---- drawing ----------------------------------------------------------------------------------------------------------------------------

std::vector<render::LineVertex> MainWindow::faceDragLines(size_t index) const {
    std::vector<render::LineVertex> out;
    if (index >= panels_.size() || !panels_[index].window || !document_) return out;
    render::ViewportWindow* vp = panels_[index].window;
    const uint32_t normal = render::packColor(0.25f, 0.8f, 1.0f, 1.0f);
    const uint32_t active = render::packColor(1.0f, 0.9f, 0.2f, 1.0f);
    const bool dragFace = transform_ && transform_->face.active;
    const bool dragResize = transform_ && transform_->resize.active;
    if (transform_ && transform_->viewport != vp) return out;
    if (transform_ && !dragFace && !dragResize) return out;

    std::optional<FaceHandle> h;
    if (dragFace) {   // the arrow follows the face as it moves
        FaceHandle f;
        if (facesFrame(*document_, transform_->face.faces, f.pivot, f.dir)) h = f;
    } else if (!transform_) {
        h = faceHandle();
    }
    if (h) {
        const double len = tools::gizmoLength(vp->rig().active().distanceTo(h->pivot));
        const render::Vec3 tip = h->pivot + h->dir * len;
        const render::Vec3 ref = std::abs(h->dir.y) < 0.9 ? render::Vec3{0, 1, 0} : render::Vec3{1, 0, 0};
        const render::Vec3 u = render::normalize(render::cross(h->dir, ref));
        const render::Vec3 v = render::cross(h->dir, u);
        const render::Vec3 base = tip - h->dir * (len * 0.18);
        const uint32_t color = dragFace ? active : normal;
        addLine(out, h->pivot, tip, color);
        for (const render::Vec3& s : {u * (len * 0.07), u * (-len * 0.07), v * (len * 0.07), v * (-len * 0.07)}) addLine(out, tip, base + s, color);
        return out;
    }

    std::optional<ResizeInfo> info;
    if (dragResize) {
        ResizeInfo r;
        r.right = transform_->resize.right;
        r.up = transform_->resize.up;
        r.metresPerPixel = transform_->resize.metresPerPixel;
        if (tools::selectionBounds(*document_, transform_->selection, r.min, r.max)) info = r;
    } else if (!transform_) {
        info = resizeInfo(vp);
    }
    if (!info) return out;
    const std::vector<tools::Handle2D> handles = tools::handles2D(info->min, info->max, info->right, info->up);
    const render::Vec3 right = axisVec(info->right), up = axisVec(info->up);
    const double half = kHandleHalfPx * info->metresPerPixel;
    for (const tools::Handle2D& handle : handles) {
        const bool on = dragResize && handle.h == transform_->resize.h && handle.v == transform_->resize.v;
        const uint32_t color = on ? active : normal;
        const render::Vec3 c = asVec(handle.pos);
        const render::Vec3 q[4] = {c + right * (-half) + up * (-half), c + right * half + up * (-half), c + right * half + up * half, c + right * (-half) + up * half};
        for (int i = 0; i < 4; ++i) addLine(out, q[i], q[(i + 1) % 4], color);
    }
    // the rectangle the corner handles sit on
    const auto at = [&](int h, int v) {
        for (const tools::Handle2D& handle : handles)
            if (handle.h == h && handle.v == v) return asVec(handle.pos);
        return render::Vec3{0, 0, 0};
    };
    const render::Vec3 corner[4] = {at(-1, 1), at(1, 1), at(1, -1), at(-1, -1)};
    for (int i = 0; i < 4; ++i) addLine(out, corner[i], corner[(i + 1) % 4], normal);
    return out;
}

} // namespace native::ui
