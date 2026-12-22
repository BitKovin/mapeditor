// ui/main_window_transform -- the transform tools of the main window (T4.1): the modal operators G / R / S, the gizmo (axis arrows, rotation rings, scale handles)
// and the origin handle of brush entities. Every pointer move computes the operation's parameter and asks tools/transform for the document version from the
// version the operation began on; that version is committed into one open history interaction, so the whole operation is one undo step and the scene follows
// every move.
#include <QCursor>
#include <QKeyEvent>
#include <QStatusBar>

#include <algorithm>
#include <cmath>

#include "doc/commands.h"
#include "core/document.h"
#include "doc/selection.h"
#include "render/picking.h"
#include "render/render_thread.h"
#include "render/viewport_window.h"
#include "tools/gizmo_overlay.h"
#include "tools/mesh/ops.h"
#include "tools/transform.h"
#include "ui/main_window.h"
#include "tools/prefab_inner.h"
#include "ui/transform_session.h"
#include "ui/view_helpers.h"

namespace native::ui {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kOriginHitPx = 8;   // the origin square of a brush entity

render::Vec3 asVec(const tools::V3& v) { return {v[0], v[1], v[2]}; }
tools::V3 asV3(const render::Vec3& v) { return {v.x, v.y, v.z}; }

const char* labelOf(tools::ModalKind k) {
    switch (k) {
        case tools::ModalKind::Grab: return "Move";
        case tools::ModalKind::Rotate: return "Rotate";
        case tools::ModalKind::Scale: return "Scale";
        case tools::ModalKind::Extrude: return "Extrude";
        case tools::ModalKind::Inset: return "Inset";
        case tools::ModalKind::Bevel: return "Bevel";
        case tools::ModalKind::LoopCut: return "Loop cut";
    }
    return "Edit";
}

} // namespace

// ---- what can be transformed --------------------------------------------------------------------------------------------------------

std::vector<doc::SelRef> MainWindow::transformSelection() const {
    std::vector<doc::SelRef> out;
    if (!selection_) return out;
    for (const doc::SelRef& r : selection_->items())
        if (!r.isFace()) out.push_back(r);   // face mode has its own tools
    return out;
}

bool MainWindow::canStartTransform() const {
    if (meshMode()) return !transform_ && meshTarget() && !meshSelection().verts.empty();
    return !transform_ && document_ && !transformSelection().empty() && pivotOf(transformSelection()).has_value();
}

size_t MainWindow::panelIndexOf(const render::ViewportWindow* vp) const {
    for (size_t i = 0; i < panels_.size(); ++i)
        if (panels_[i].window == vp) return i;
    return panels_.size();
}

// ---- starting -------------------------------------------------------------------------------------------------------------------------

bool MainWindow::startTransform(render::ViewportWindow* vp, tools::ModalKind kind, const std::optional<tools::mesh::Edge>& edge) {
    if (transform_ || knife_ || clip_ || !document_ || !vp) return false;
    if (meshMode()) return startMeshTransform(vp, kind, edge);
    if (kind != tools::ModalKind::Grab && kind != tools::ModalKind::Rotate && kind != tools::ModalKind::Scale) return false;
    const std::vector<doc::SelRef> sels = transformSelection();
    if (sels.empty()) return false;
    if (sels.size() == 1 && tools::isInner(sels[0]) && kind == tools::ModalKind::Scale) {
        statusBar()->showMessage(QStringLiteral("An entity inside a prefab cannot be scaled: open the prefab to change its size"), 5000);
        return false;
    }
    const auto pivot = kind == tools::ModalKind::Grab ? pivotOf(sels) : turnPivot(sels);
    if (!pivot) return false;
    const size_t index = panelIndexOf(vp);
    if (index >= panels_.size()) return false;
    auto t = std::make_unique<TransformSession>();
    t->source = TransformSession::Source::Modal;
    t->kind = kind;
    t->viewport = vp;
    t->panelIndex = index;
    t->base = document_;
    t->selection = sels;
    t->pivot = asVec(*pivot);
    t->basis = transformBasis(*vp);
    t->label = labelOf(kind);
    const render::ViewState view = vp->currentView();
    const QSizeF size = vp->size();
    t->mouse0 = t->mouse = vp->lastMousePos();
    t->forward = render::rayThrough(view.viewProj, 0, 0).dir;
    t->startPoint = tools::planePoint(rayAt(view, size, t->mouse0), t->pivot, t->forward).value_or(t->pivot);
    t->screenPivot = screenOf(view, size, t->pivot);
    history_->beginInteraction(t->label);
    transform_ = std::move(t);
    refreshGizmos();
    showTransformStatus();
    emit transformChanged();
    refreshCursorUnderPointer();   // DX.1: the cursor follows the running transform
    return true;
}

namespace {
// The ray seen from the rotated axes around `pivot`, so the axis-aligned gizmo maths works for any orientation.
render::Ray inBasis(const render::Ray& ray, const render::Vec3& pivot, const tools::Mat3& basis) {
    const tools::V3 o = tools::fromWorldAxes(basis, {ray.origin.x - pivot.x, ray.origin.y - pivot.y, ray.origin.z - pivot.z});
    const tools::V3 d = tools::fromWorldAxes(basis, {ray.dir.x, ray.dir.y, ray.dir.z});
    return {{pivot.x + o[0], pivot.y + o[1], pivot.z + o[2]}, {d[0], d[1], d[2]}};
}
render::Vec3 turned(const tools::Mat3& basis, const render::Vec3& v) {
    const tools::V3 w = tools::toWorldAxes(basis, {v.x, v.y, v.z});
    return {w[0], w[1], w[2]};
}
render::Vec3 unturned(const tools::Mat3& basis, const render::Vec3& v) {
    const tools::V3 w = tools::fromWorldAxes(basis, {v.x, v.y, v.z});
    return {w[0], w[1], w[2]};
}
} // namespace

bool MainWindow::beginGizmoDrag(render::ViewportWindow* vp, QPointF p, bool extrude) {
    if (transform_ || !document_ || !vp) return false;
    const size_t index = panelIndexOf(vp);
    if (index >= panels_.size()) return false;
    const GizmoTarget g = gizmoTarget(vp);
    if (!g.valid) return false;
    const render::ViewState view = vp->currentView();
    const QSizeF size = vp->size();
    const render::Ray ray = rayAt(view, size, p);
    const tools::Axis axis = gizmoAxisAt(vp, g, p);
    if (axis < 0) return false;
    if (g.mode == render::GizmoMode::Scale && transformSelection().size() == 1 && tools::isInner(transformSelection()[0])) {
        statusBar()->showMessage(QStringLiteral("An entity inside a prefab cannot be scaled: open the prefab to change its size"), 5000);
        return false;
    }
    auto t = std::make_unique<TransformSession>();
    t->source = TransformSession::Source::Gizmo;
    t->kind = g.mode == render::GizmoMode::Rotate ? tools::ModalKind::Rotate : (g.mode == render::GizmoMode::Scale ? tools::ModalKind::Scale : tools::ModalKind::Grab);
    t->viewport = vp;
    t->panelIndex = index;
    t->base = document_;
    t->selection = transformSelection();
    t->pivot = g.pivot;
    t->axis = axis;
    t->basis = g.basis;
    if (meshMode() && !setupMeshSession(*t, t->kind, std::nullopt)) return false;
    if (extrude) {   // Shift + the move arrow in face mode: Extrude along the arrow
        if (!meshMode() || t->kind != tools::ModalKind::Grab || t->mesh.mode != tools::mesh::SelMode::Face || t->mesh.startSel.faces.empty()) return false;
        t->mesh.faces = t->mesh.startSel.faces;
        t->mesh.extrudeDrag = true;
        t->mesh.proportional = false;
        t->label = "Extrude";
    }
    t->mouse0 = t->mouse = p;
    t->originEntity = g.originEntity;
    t->label = t->mesh.extrudeDrag ? "Extrude" : g.originEntity.empty() ? labelOf(t->kind) : "Move origin";
    if (t->kind == tools::ModalKind::Rotate) {
        const auto a = tools::ringAngle(inBasis(ray, t->pivot, t->basis), t->pivot, axis);
        if (!a) return false;
        t->startT = *a;
    } else {
        const auto d = tools::axisDistance(inBasis(ray, t->pivot, t->basis), t->pivot, axis);
        if (!d) return false;
        t->startT = *d;
    }
    history_->beginInteraction(t->label);
    transform_ = std::move(t);
    refreshGizmos();
    return true;
}

// ---- running ----------------------------------------------------------------------------------------------------------------------------

void MainWindow::updateTransform() {
    if (!transform_ || !document_) return;
    TransformSession& t = *transform_;
    render::ViewportWindow* vp = t.viewport;
    const render::ViewState view = vp->currentView();
    const QSizeF size = vp->size();
    const render::ViewportSettings& settings = vp->rig().settings();
    const render::Ray ray = rayAt(view, size, t.mouse);
    const tools::V3 pivot = asV3(t.pivot);
    tools::Affine map;
    bool flip = false;
    std::shared_ptr<const doc::DocumentVersion> after;
    const std::optional<double> typed = tools::typedValue(t.typed);
    // the document version a point map gives: the selection's objects, or the picked vertices of the edited brush (with proportional editing when it is on)
    const core::texplan::InfoFn info = texEnv_ ? texEnv_->infoFn() : core::texplan::InfoFn{};
    const auto moved = [&](const tools::Affine& m, bool flipIt) -> std::shared_ptr<const doc::DocumentVersion> {
        if (!t.mesh.active && t.selection.size() == 1 && tools::isInner(t.selection[0])) {   // DX.18b: an override of the instance
            const auto inner = tools::innerEntity(*t.base, *prefabLib_, t.selection[0]);
            if (!inner) return t.base;
            const tools::EditResult r = t.kind == tools::ModalKind::Rotate ? tools::rotateInner(t.base, *inner, m.m) : tools::moveInner(t.base, *inner, m(inner->worldOrigin()));
            return r.version ? r.version : t.base;
        }
        if (!t.mesh.active) return tools::transformSelections(t.base, t.selection, m, flipIt, uvLock_, entityDefinitions());
        const tools::mesh::PointFn fn = [m](const core::Vec3& p, uint32_t) {
            const tools::V3 q = m({p.x, p.y, p.z});
            return core::Vec3{q[0], q[1], q[2]};
        };
        const bool prop = t.mesh.proportional;
        const double radius = t.mesh.radius;
        const bool lock = uvLock_;
        return meshAfter(t, [fn, prop, radius, info, lock](const core::Brush& b, const tools::mesh::MeshSel& s) {
            return prop ? tools::mesh::proportionalVerts(b, s.verts, fn, radius, lock, info) : tools::mesh::transformVerts(b, s.verts, fn, lock, info);
        });
    };

    if (t.angle.active) {
        updateAngleDrag(t);
        return;
    }
    if (t.light.active) {
        updateLightDrag(t);
        return;
    }
    if (t.face.active) {
        updateFaceDrag(t);
        return;
    }
    if (t.resize.active) {
        updateResize(t);
        return;
    }
    if (t.mesh.active && (t.kind == tools::ModalKind::Extrude || t.kind == tools::ModalKind::Inset || t.kind == tools::ModalKind::Bevel || t.kind == tools::ModalKind::LoopCut)) {
        MeshSession& m = t.mesh;
        const double step = render::snapStep(settings);
        tools::mesh::MeshOpFn op;
        if (t.kind == tools::ModalKind::LoopCut) {
            double frac = t.value;
            if (typed) frac = *typed;
            else if (const auto along = tools::lineDistance(ray, m.railFrom, m.railDir); along && m.railLength > 1e-9) frac = *along / m.railLength;
            m.fraction = std::min(0.999, std::max(0.001, frac));
            t.value = m.fraction;
            const tools::mesh::Edge edge = m.edge;
            const double f = m.fraction;
            op = [edge, f, info](const core::Brush& b, const tools::mesh::MeshSel&) { return tools::mesh::loopCut(b, edge, f, info); };
        } else {
            double dist = t.value;
            if (typed) {
                dist = *typed;
            } else if (t.kind == tools::ModalKind::Extrude) {
                if (const auto along = tools::lineDistance(ray, t.pivot, m.dir)) dist = step > 0 ? std::round((*along - m.t0) / step) * step : *along - m.t0;
            } else {
                dist = tools::widthFromMouse({t.mouse0.x(), t.mouse0.y()}, {t.mouse.x(), t.mouse.y()}, m.metresPerPixel, step > 0 ? step / 2 : 0);
            }
            t.value = dist;
            const std::vector<uint32_t> faces = m.faces;
            const std::vector<tools::mesh::Edge> edges = m.edges;
            const int segments = m.segments;
            const tools::ModalKind kind = t.kind;
            op = [kind, faces, edges, dist, segments, info](const core::Brush& b, const tools::mesh::MeshSel& s) {
                if (kind == tools::ModalKind::Extrude) return tools::mesh::extrudeFaces(b, faces, dist, std::nullopt, info);
                if (kind == tools::ModalKind::Inset) return tools::mesh::insetFaces(b, faces, dist, info);
                return tools::mesh::bevelEdges(b, s.edges.empty() ? edges : s.edges, dist, segments, info);
            };
        }
        after = meshAfter(t, op);
        if (!after) return;
        if (after != document_) history_->commit({t.label, document_, after});
        meshApplied(t);
        refreshGizmos();
        showTransformStatus();
        return;
    }

    if (t.source == TransformSession::Source::Modal) {
        const render::Vec3 toward = t.forward * -1.0;
        switch (t.kind) {
            case tools::ModalKind::Grab: {
                render::Vec3 delta{0, 0, 0};
                if (typed) delta = turned(t.basis, tools::axisDir(t.axis < 0 ? 0 : t.axis)) * *typed;
                else if (t.axis < 0) delta = tools::grabDelta(ray, t.startPoint, t.pivot, t.forward, t.axis, render::snapStep(settings));
                else {   // held to an axis: worked out where that axis is a world axis
                    const render::Vec3 local = unturned(t.basis, t.startPoint - t.pivot);
                    delta = turned(t.basis, tools::grabDelta(inBasis(ray, t.pivot, t.basis), t.pivot + local, t.pivot, unturned(t.basis, t.forward), t.axis, render::snapStep(settings)));
                }
                if (const auto snapped = vertexSnapped(t)) delta = *snapped;
                t.value = render::length(delta);
                map = tools::translateBy(asV3(delta));
                break;
            }
            case tools::ModalKind::Rotate: {
                const render::Vec3 axisVec = t.axis < 0 ? toward : turned(t.basis, tools::axisDir(t.axis));
                const double angle = typed ? *typed * kPi / 180.0
                                           : tools::rotateAngle(t.screenPivot, {t.mouse0.x(), t.mouse0.y()}, {t.mouse.x(), t.mouse.y()}, render::dot(axisVec, toward) >= 0,
                                                                render::rotSnapRadians(settings));
                t.value = angle;
                map = tools::rotateAbout(pivot, asV3(axisVec), angle);
                break;
            }
            default: {
                const double f = typed ? *typed : tools::scaleFactor(t.screenPivot, {t.mouse0.x(), t.mouse0.y()}, {t.mouse.x(), t.mouse.y()}, render::scaleSnapStep(settings));
                t.value = f;
                const render::Vec3 vec = tools::scaleVector(f == 0 ? 1e-6 : f, t.axis);
                map = tools::scaleAlong(pivot, t.basis, asV3(vec));
                flip = tools::mirrors(asV3(vec));
                break;
            }
        }
        after = moved(map, flip);
    } else if (t.kind == tools::ModalKind::Rotate) {
        const auto a = tools::ringAngle(inBasis(ray, t.pivot, t.basis), t.pivot, t.axis);
        if (!a) return;
        double delta = tools::angleDelta(t.startT, *a);
        const double snap = render::rotSnapRadians(settings);
        if (snap > 0) delta = std::round(delta / snap) * snap;
        t.value = delta;
        map = tools::rotateAbout(pivot, asV3(turned(t.basis, tools::axisDir(t.axis))), delta);
        after = moved(map, false);
    } else if (t.kind == tools::ModalKind::Scale) {
        const auto d = tools::axisDistance(inBasis(ray, t.pivot, t.basis), t.pivot, t.axis);
        if (!d || std::fabs(t.startT) < 1e-6) return;
        double f = *d / t.startT;
        const double snap = render::scaleSnapStep(settings);
        if (snap > 0) f = std::round(f / snap) * snap;
        if (std::fabs(f) < 0.01) return;
        t.value = f;
        tools::V3 vec{1, 1, 1};
        vec[static_cast<size_t>(t.axis)] = f;
        after = moved(tools::scaleAlong(pivot, t.basis, vec), f < 0);
    } else {
        render::Vec3 delta = turned(t.basis, tools::dragDelta(inBasis(ray, t.pivot, t.basis), t.pivot, t.axis, t.startT, render::snapStep(settings)));
        if (const auto snapped = vertexSnapped(t)) delta = *snapped;
        t.value = render::length(delta);
        if (!t.originEntity.empty()) {
            after = tools::moveEntityOrigin(t.base, t.originEntity, asV3(delta));
        } else if (t.mesh.extrudeDrag) {
            const std::vector<uint32_t> faces = t.mesh.faces;
            const core::Vec3 along{delta.x, delta.y, delta.z};
            after = meshAfter(t, [faces, along, info](const core::Brush& b, const tools::mesh::MeshSel&) { return tools::mesh::extrudeFaces(b, faces, 0, along, info); });
        } else {
            after = moved(tools::translateBy(asV3(delta)), false);
        }
    }
    if (!after) return;   // an invalid result (a brush that would not be valid): the last good version stays
    if (after != document_) history_->commit({t.label, document_, after});
    if (t.mesh.active) meshApplied(t);
    refreshGizmos();
    showTransformStatus();
}

void MainWindow::showTransformStatus() {
    if (!transform_) return;
    const TransformSession& t = *transform_;
    if (t.source == TransformSession::Source::Modal) {
        statusBar()->showMessage(QString::fromUtf8(tools::describeModal(t.kind, t.value, t.axis, t.typed, t.kind == tools::ModalKind::Bevel ? t.mesh.segments : -1).c_str()));
        return;
    }
    char buf[96];
    if (t.face.active) {
        if (t.face.faces.size() > 1) std::snprintf(buf, sizeof buf, "Drag %zu faces: %.3f m", t.face.faces.size(), t.value);
        else std::snprintf(buf, sizeof buf, "Drag face: %.3f m", t.value);
        statusBar()->showMessage(QString::fromUtf8(buf));
        return;
    }
    if (t.resize.active) {
        std::snprintf(buf, sizeof buf, "Resize: %.3f × %.3f m", t.resize.width, t.resize.height);
        statusBar()->showMessage(QString::fromUtf8(buf));
        return;
    }
    if (t.kind == tools::ModalKind::Rotate) std::snprintf(buf, sizeof buf, "Rotate %c: %.1f\xC2\xB0", "XYZ"[t.axis], t.value * 180.0 / kPi);
    else if (t.kind == tools::ModalKind::Scale) std::snprintf(buf, sizeof buf, "Scale %c: \xC3\x97%.2f", "XYZ"[t.axis], t.value);
    else std::snprintf(buf, sizeof buf, "%s %c: %.3f m", t.label.c_str(), "XYZ"[t.axis], t.value);
    statusBar()->showMessage(QString::fromUtf8(buf));
}

void MainWindow::endTransform(bool confirm) {
    if (!transform_) return;
    const std::shared_ptr<const doc::DocumentVersion> base = transform_->base;
    if (!confirm && document_ != base) history_->commit({transform_->label, document_, base});   // back to where it began: the interaction then pushes nothing
    history_->endInteraction();
    const std::string label = transform_->label;
    const MeshSession mesh = transform_->mesh;
    transform_.reset();
    if (mesh.active && !confirm) {   // the picked elements as they were
        if (!selection_->primary() || selection_->primary()->entityId != mesh.entityId || selection_->primary()->brushId != mesh.brushId) selection_->select(doc::SelRef::brush(mesh.entityId, mesh.brushId));
        if (const auto target = meshTarget()) selection_->setMesh(tools::mesh::toDocSel(target->brush(), mesh.startSel));
    }
    statusBar()->showMessage(confirm ? QString::fromStdString(label) : QStringLiteral("Cancelled"), 3000);
    refreshGizmos();
    emit transformChanged();
    refreshCursorUnderPointer();   // DX.1: the cursor follows the ended transform
}

void MainWindow::toggleTransformAxis(int axis) {
    if (!transform_ || transform_->source != TransformSession::Source::Modal) return;
    transform_->axis = transform_->axis == axis ? -1 : axis;
    updateTransform();
}

// ---- input ------------------------------------------------------------------------------------------------------------------------------

bool MainWindow::transformKey(const QKeyEvent& e, bool press) {
    if (press && transform_ && e.key() == Qt::Key_V && e.modifiers() == Qt::NoModifier && transform_->kind == tools::ModalKind::Grab && !transform_->mesh.active &&
        !transform_->face.active && !transform_->resize.active && transform_->originEntity.empty()) {
        transform_->vertexSnap = !transform_->vertexSnap;
        updateTransform();
        statusBar()->showMessage(transform_->vertexSnap ? QStringLiteral("Vertex snap on: point at a corner of another brush (V turns it off)")
                                                        : QStringLiteral("Vertex snap off"), 3000);
        return true;
    }
    if (!transform_ || (transform_->source != TransformSession::Source::Modal && !transform_->face.active) || !press) return false;
    const Qt::KeyboardModifiers refused = transform_->face.active ? Qt::ControlModifier | Qt::MetaModifier   // Alt is held through an Alt + drag
                                                                  : Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
    if (e.modifiers() & refused) return false;
    std::string key;
    switch (e.key()) {
        case Qt::Key_0: case Qt::Key_1: case Qt::Key_2: case Qt::Key_3: case Qt::Key_4:
        case Qt::Key_5: case Qt::Key_6: case Qt::Key_7: case Qt::Key_8: case Qt::Key_9: key = std::string(1, static_cast<char>('0' + (e.key() - Qt::Key_0))); break;
        case Qt::Key_Period: key = "."; break;
        case Qt::Key_Comma: key = ","; break;
        case Qt::Key_Minus: key = "-"; break;
        case Qt::Key_Backspace: key = "Backspace"; break;
        default: return false;
    }
    const auto next = tools::typeInto(transform_->typed, key);
    if (!next) return false;
    transform_->typed = *next;
    updateTransform();
    return true;
}

bool MainWindow::transformMouse(size_t index, const actions::InputEvent& e) {
    using Type = actions::InputEvent::Type;
    if (index >= panels_.size()) return false;
    render::ViewportWindow* vp = panels_[index].window;
    if (transform_) {
        if (transform_->viewport != vp) return false;
        if (e.type == Type::MouseMove) {
            transform_->mouse = QPointF(e.x, e.y);
            updateTransform();
            return true;
        }
        if (transform_->source == TransformSession::Source::Gizmo && e.type == Type::MouseRelease && e.button == 1) {
            endTransform(true);
            return true;
        }
        return false;   // modal: a click confirms, a right click cancels (keymap, context modal:transform)
    }
    if (e.type == Type::MouseMove) {
        if (router_.holding()) {
            updateAltHover(nullptr, std::nullopt, false);   // a camera drag or a box select owns the move
            updateMeshHover(nullptr, std::nullopt);
            return false;
        }
        updateAltHover(vp, QPointF(e.x, e.y), e.mods == actions::kAlt);
        if (meshMode() && !transform_) updateMeshHover(vp, QPointF(e.x, e.y));
        const GizmoTarget g = gizmoTarget(vp);
        const tools::Axis axis = g.valid ? gizmoAxisAt(vp, g, QPointF(e.x, e.y)) : -1;
        if (axis != gizmoHover_.axis || index != gizmoHover_.panel) {
            gizmoHover_ = {index, axis};
            refreshGizmo(index);
        }
        return false;
    }
    if (e.type == Type::MousePress && e.button == 1 && e.mods == actions::kAlt && beginFaceDrag(vp, QPointF(e.x, e.y), true)) return true;
    if (e.type == Type::MousePress && e.button == 1 && e.mods == 0 && beginLightDrag(vp, QPointF(e.x, e.y))) return true;
    if (e.type == Type::MousePress && e.button == 1 && (e.mods == 0 || e.mods == actions::kShift) && beginAngleDrag(vp, QPointF(e.x, e.y), e.mods == actions::kShift)) return true;
    const bool shiftExtrude = e.mods == actions::kShift && meshMode() && meshElement() == tools::mesh::SelMode::Face && !meshSelection().faces.empty() && vp->rig().settings().gizmo == render::GizmoMode::Move;
    if (e.type == Type::MousePress && e.button == 1 && (e.mods == 0 || shiftExtrude)) {
        if (!shiftExtrude && originHit(vp, QPointF(e.x, e.y))) return true;   // the square sits on the gizmo's pivot: it wins
        if (!shiftExtrude && beginResizeDrag(vp, QPointF(e.x, e.y))) return true;   // the 2D resize handles and the arrow of a selected face come before the gizmo
        if (!shiftExtrude && beginFaceDrag(vp, QPointF(e.x, e.y), false)) return true;
        if (beginGizmoDrag(vp, QPointF(e.x, e.y), shiftExtrude)) return true;
        if (!originSel_.empty()) {   // a click that grabs neither the origin nor its gizmo ends the origin editing
            originSel_.clear();
            refreshGizmos();
        }
    }
    return false;
}

// ---- the gizmo ----------------------------------------------------------------------------------------------------------------------------

MainWindow::GizmoTarget MainWindow::gizmoTarget(render::ViewportWindow* vp) {
    GizmoTarget g;
    if (!document_ || transform_ || !vp || tool_ != Tool::Select || box_ || knife_ || clip_ || uv_) return g;
    if (meshMode()) {   // the gizmo sits on the centre of the picked vertices
        const auto target = meshTarget();
        const tools::mesh::MeshSel sel = meshSelection();
        if (!target || sel.verts.empty()) return g;
        const core::Vec3 c = tools::mesh::centroid(target->brush(), sel.verts);
        g.pivot = {c.x, c.y, c.z};
        g.mode = vp->rig().settings().gizmo;
        g.length = tools::gizmoLength(vp->rig().active().distanceTo(g.pivot));
        g.valid = true;
        return g;
    }
    const std::vector<doc::SelRef> sels = transformSelection();
    if (sels.empty()) return g;
    if (!originSel_.empty()) {
        const int ei = document_->findEntity(originSel_);
        if (ei < 0) return g;
        const core::Vec3 o = document_->entities[static_cast<size_t>(ei)]->typed.origin;
        g.pivot = {o.x, o.y, o.z};
        g.mode = render::GizmoMode::Move;   // with the origin selected it is always the move gizmo
        g.originEntity = originSel_;
    } else {
        const auto pivot = vp->rig().settings().gizmo == render::GizmoMode::Move ? pivotOf(sels) : turnPivot(sels);
        if (!pivot) return g;
        g.pivot = asVec(*pivot);
        g.mode = vp->rig().settings().gizmo;
    }
    if (originSel_.empty()) g.basis = transformBasis(*vp);
    g.length = tools::gizmoLength(vp->rig().active().distanceTo(g.pivot));
    g.valid = true;
    return g;
}

tools::Mat3 MainWindow::transformBasis(render::ViewportWindow& vp) const {
    if (!document_) return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const render::CameraBasis b = vp.rig().active().basis();
    return tools::orientationBasis(*document_, selection_->items(), orientation_, {b.right.x, b.right.y, b.right.z}, {b.up.x, b.up.y, b.up.z});
}

void MainWindow::setOrientation(tools::Orientation o) {
    orientation_ = o;
    static const char* const kNames[] = {"world", "local (the object's own angles)", "face normal", "view"};
    statusBar()->showMessage(QStringLiteral("Transform orientation: %1").arg(QLatin1String(kNames[static_cast<int>(o)])), 4000);
    refreshGizmos();
}

tools::Axis MainWindow::gizmoAxisAt(render::ViewportWindow* vp, const GizmoTarget& g, QPointF p) {
    const render::ViewState view = vp->currentView();
    const render::Ray ray = inBasis(rayAt(view, vp->size(), p), g.pivot, g.basis);
    return g.mode == render::GizmoMode::Rotate ? tools::hitRing(ray, g.pivot, g.length, g.length * 0.06) : tools::hitAxis(ray, g.pivot, g.length * 1.15, g.length * 0.07);
}

// A click on the origin square of a selected brush entity with a custom origin selects that origin: the usual move gizmo then moves it alone.
bool MainWindow::originHit(render::ViewportWindow* vp, QPointF p) {
    if (!document_ || !vp || !originSel_.empty()) return false;
    const render::ViewState view = vp->currentView();
    std::string hit;
    double best = kOriginHitPx;
    for (const auto& [id, origin] : originHandles()) {
        const tools::Pixel s = screenOf(view, vp->size(), origin);
        const double d = std::hypot(s.x - p.x(), s.y - p.y());
        if (d <= best) {
            best = d;
            hit = id;
        }
    }
    if (hit.empty()) return false;
    gizmoHover_ = {panelIndexOf(vp), -1};
    return selectOrigin(hit);
}

bool MainWindow::selectOrigin(const std::string& entityId) {
    const auto handles = originHandles();
    if (std::none_of(handles.begin(), handles.end(), [&](const auto& h) { return h.first == entityId; })) return false;
    originSel_ = entityId;
    refreshGizmos();
    statusBar()->showMessage(QStringLiteral("Origin selected: drag an arrow to move it (Esc or a click elsewhere to finish)"), 6000);
    return true;
}

void MainWindow::leaveOrigin() {
    if (originSel_.empty()) return;
    originSel_.clear();
    refreshGizmos();
}

std::vector<render::LineVertex> MainWindow::gizmoLinesFor(size_t index) {
    std::vector<render::LineVertex> lines = gizmoLinesOnly(index);
    if (index >= panels_.size()) return lines;
    if (tempPivot_ && panels_[index].window) {   // the temporary pivot: a cross
        render::ViewportWindow* vp = panels_[index].window;
        const render::Vec3 at = asVec(*tempPivot_);
        const double half = 8.0 * tools::metresPerPixelAt(vp->rig().active().distanceTo(at), vp->rig().active().fovY, std::max(1, vp->height()));
        const uint32_t color = render::packColor(1.0f, 0.55f, 0.1f, 1.0f);
        for (int axis = 0; axis < 3; ++axis) {
            tools::V3 a = *tempPivot_, b = *tempPivot_;
            a[static_cast<size_t>(axis)] -= half;
            b[static_cast<size_t>(axis)] += half;
            lines.push_back({{static_cast<float>(a[0]), static_cast<float>(a[1]), static_cast<float>(a[2])}, color});
            lines.push_back({{static_cast<float>(b[0]), static_cast<float>(b[1]), static_cast<float>(b[2])}, color});
        }
    }
    const std::vector<render::LineVertex> xray = xrayLines();
    lines.insert(lines.end(), xray.begin(), xray.end());
    const std::vector<render::LineVertex> figure = scaleFigureLinesFor(index);
    lines.insert(lines.end(), figure.begin(), figure.end());
    if (snapMarker_ && snapMarker_->panel == index && snapMarkerWanted()) {   // DX.3
        const uint32_t color = render::packColor(0.45f, 0.85f, 1.0f, 1.0f);
        const std::vector<float>& flat = snapMarker_->lines;
        for (size_t i = 0; i + 2 < flat.size(); i += 3) lines.push_back({{flat[i], flat[i + 1], flat[i + 2]}, color});
    }
    if (pickDrag_.viewport == panels_[index].window && pickDrag_.lasso.size() > 1 && panels_[index].window) {   // the lasso being drawn, closed
        render::ViewportWindow* vp = panels_[index].window;
        const uint32_t color = render::packColor(1.0f, 1.0f, 1.0f, 0.9f);
        const auto at = [&](const QPointF& p) {   // one metre along the ray: just in front of the camera
            const render::Ray ray = rayAt(vp->currentView(), vp->size(), p);
            const render::Vec3 q = ray.origin + ray.dir * 1.0;
            return render::LineVertex{{static_cast<float>(q.x), static_cast<float>(q.y), static_cast<float>(q.z)}, color};
        };
        for (size_t i = 0; i < pickDrag_.lasso.size(); ++i) {
            lines.push_back(at(pickDrag_.lasso[i]));
            lines.push_back(at(pickDrag_.lasso[(i + 1) % pickDrag_.lasso.size()]));
        }
    }
    if (meshMode() && !box_) {   // the vertex markers of mesh mode are drawn with the gizmo
        const std::vector<render::LineVertex> verts = meshVertexLines(index);
        lines.insert(lines.end(), verts.begin(), verts.end());
    }
    return lines;
}

std::vector<render::LineVertex> MainWindow::gizmoLinesOnly(size_t index) {
    if (index >= panels_.size()) return {};
    render::ViewportWindow* vp = panels_[index].window;
    if (!vp) return {};
    if (box_) return boxPreviewLines(index);   // the drawing in progress replaces the gizmo
    if (knife_) return knifeLines(index);      // so does the knife
    if (clip_) return clipperLines(index);     // and the clipper
    if (measure_) return measureLines(index);  // and the measuring
    if (uv_ && !transform_) return uvLines(index);   // the UV manipulator instead of the gizmo
    if (transform_ && transform_->source == TransformSession::Source::Modal) {   // no gizmo; a turn or scale shows what it is about
        const TransformSession& t = *transform_;
        if (t.kind == tools::ModalKind::Grab || t.mesh.active || !vp) return {};
        const render::CameraBasis b = vp->rig().active().basis();
        const double d = vp->rig().active().distanceTo(t.pivot);
        const double half = 6.0 * tools::metresPerPixelAt(d, vp->rig().active().fovY, std::max(1, vp->height()));
        return tools::originHandleLines(t.pivot, b.right, b.up, half, true);
    }
    if (transform_ && transform_->light.active) return lightHandleLinesFor(index);
    if (transform_ && transform_->angle.active) return angleHandleLinesFor(index);   // the entity turns: the diamond follows the arrow
    if (transform_ && (transform_->face.active || transform_->resize.active)) return faceDragLines(index);   // a face drag / 2D resize shows its handles
    GizmoTarget g;
    tools::Axis active = -1;
    if (transform_) {   // a gizmo drag: the gizmo follows the pivot, the dragged handle is highlighted
        if (transform_->viewport != vp) return {};
        const TransformSession& t = *transform_;
        g.valid = true;
        g.pivot = t.pivot;
        g.basis = t.basis;
        g.mode = t.kind == tools::ModalKind::Rotate ? render::GizmoMode::Rotate : (t.kind == tools::ModalKind::Scale ? render::GizmoMode::Scale : render::GizmoMode::Move);
        g.length = tools::gizmoLength(vp->rig().active().distanceTo(g.pivot));
        active = t.axis;
        if (g.mode == render::GizmoMode::Move) {
            // moving: the pivot is where the selection now is
            std::optional<tools::V3> now = !t.originEntity.empty() || t.mesh.active ? std::optional<tools::V3>{} : pivotOf(t.selection);
            if (t.mesh.active) {   // the picked vertices are where they are now
                const auto target = meshTarget();
                const tools::mesh::MeshSel sel = meshSelection();
                if (target && !sel.verts.empty()) {
                    const core::Vec3 c = tools::mesh::centroid(target->brush(), sel.verts);
                    now = tools::V3{c.x, c.y, c.z};
                }
            }
            if (now) g.pivot = asVec(*now);
            else if (!t.originEntity.empty()) {
                const int ei = document_->findEntity(t.originEntity);
                if (ei >= 0) {
                    const core::Vec3 o = document_->entities[static_cast<size_t>(ei)]->typed.origin;
                    g.pivot = {o.x, o.y, o.z};
                }
            }
            g.length = tools::gizmoLength(vp->rig().active().distanceTo(g.pivot));
        }
    } else {
        std::vector<render::LineVertex> handle;
        for (const auto& [id, origin] : originHandles()) {   // the square of every selected brush entity with a custom origin
            const render::CameraBasis b = vp->rig().active().basis();
            const double d = vp->rig().active().distanceTo(origin);
            const double half = 5.0 * tools::metresPerPixelAt(d, vp->rig().active().fovY, std::max(1, vp->height()));
            const std::vector<render::LineVertex> square = tools::originHandleLines(origin, b.right, b.up, half, originSel_ == id);
            handle.insert(handle.end(), square.begin(), square.end());
        }
        const std::vector<render::LineVertex> extra = faceDragLines(index);   // the arrow of the selected face / the 2D resize handles
        handle.insert(handle.end(), extra.begin(), extra.end());
        const std::vector<render::LineVertex> angle = angleHandleLinesFor(index);   // the diamond of a selected point entity
        handle.insert(handle.end(), angle.begin(), angle.end());
        const std::vector<render::LineVertex> light = lightHandleLinesFor(index);   // radius / cone of a selected light
        handle.insert(handle.end(), light.begin(), light.end());
        const std::vector<render::LineVertex> hover = altHoverLines(index);   // the face under the pointer while Alt is held
        handle.insert(handle.end(), hover.begin(), hover.end());
        g = gizmoTarget(vp);
        if (!g.valid) return handle;
        if (gizmoHover_.panel == index) active = gizmoHover_.axis;
        std::vector<render::LineVertex> lines = orientedGizmoLines(g, active);
        lines.insert(lines.end(), handle.begin(), handle.end());
        return lines;
    }
    return orientedGizmoLines(g, active);
}

std::vector<render::LineVertex> MainWindow::orientedGizmoLines(const GizmoTarget& g, tools::Axis active) {
    std::vector<render::LineVertex> lines = tools::gizmoLines(g.pivot, g.length, g.mode, active);
    for (render::LineVertex& v : lines) {
        const render::Vec3 w = turned(g.basis, {v.pos[0] - g.pivot.x, v.pos[1] - g.pivot.y, v.pos[2] - g.pivot.z});
        v.pos[0] = static_cast<float>(g.pivot.x + w.x);
        v.pos[1] = static_cast<float>(g.pivot.y + w.y);
        v.pos[2] = static_cast<float>(g.pivot.z + w.z);
    }
    return lines;
}

// Where the origin squares are: one for every selected brush entity with a custom origin.
std::vector<std::pair<std::string, render::Vec3>> MainWindow::originHandles() const {
    std::vector<std::pair<std::string, render::Vec3>> out;
    if (!document_ || transform_ || tool_ != Tool::Select || box_) return out;
    for (const doc::SelRef& s : transformSelection()) {
        if (!s.instancePath.empty() || s.entityId.empty()) continue;
        const int ei = document_->findEntity(s.entityId);
        if (ei < 0) continue;
        const doc::EntityNode& node = *document_->entities[static_cast<size_t>(ei)];
        const core::Entity& e = node.typed;
        if (e.classname == "worldspawn" || node.brushes.empty() || !core::EntityClassRegistry::showsCustomOriginGizmo(e.classname)) continue;
        if (std::none_of(out.begin(), out.end(), [&](const auto& o) { return o.first == s.entityId; })) out.emplace_back(s.entityId, render::Vec3{e.origin.x, e.origin.y, e.origin.z});
    }
    return out;
}

tools::PivotBounds MainWindow::pivotBounds() const {
    tools::PivotBounds bounds;
    bounds.boxOf = scene::classBoxes(entityDefinitions());
    bounds.inner = [this](const doc::SelRef& sel) -> std::optional<tools::V3> {
        if (!document_ || !prefabLib_ || !tools::isInner(sel)) return std::nullopt;
        const auto inner = tools::innerEntity(*document_, *prefabLib_, sel);
        // a brush entity's origin override would move its pivot and leave its brushes: not offered
        if (!inner || !inner->local.brushes.empty()) return std::nullopt;
        return inner->worldOrigin();
    };
    bounds.instance = [this](const std::string& id) -> std::optional<scene::Box> {
        const auto snapshot = picker_ ? picker_->snapshot() : nullptr;
        if (!snapshot || !snapshot->doc || !snapshot->prefabs) return std::nullopt;
        core::Vec3 origin{0, 0, 0};
        bool known = false;
        for (const auto& inst : snapshot->doc->instances)
            if (inst->typed.id == id) {
                origin = inst->typed.origin;
                known = true;
            }
        if (!known) return std::nullopt;
        const scene::BoxOf boxOf = scene::classBoxes(entityDefinitions());
        scene::Box box{{1e300, 1e300, 1e300}, {-1e300, -1e300, -1e300}};
        bool any = false;
        const auto grow = [&](double x, double y, double z) {
            const scene::V3 p{x - origin.x, y - origin.y, z - origin.z};
            for (size_t k = 0; k < 3; ++k) {
                box.min[k] = std::min(box.min[k], p[k]);
                box.max[k] = std::max(box.max[k], p[k]);
            }
            any = true;
        };
        for (const auto& expansion : snapshot->prefabs->instances) {
            if (!expansion || expansion->instanceId != id || !expansion->entities) continue;
            for (const core::ResolvedEntity& r : *expansion->entities) {
                for (const core::Brush& b : r.entity.brushes) {
                    core::Vec3 lo, hi;
                    if (!b.bounds(lo, hi)) continue;
                    grow(lo.x, lo.y, lo.z);
                    grow(hi.x, hi.y, hi.z);
                }
                if (r.entity.brushes.empty()) {
                    const scene::Box point = scene::boundsOfBox(scene::pointBox(r.entity, boxOf));
                    grow(point.min[0], point.min[1], point.min[2]);
                    grow(point.max[0], point.max[1], point.max[2]);
                }
            }
        }
        if (!any) return std::nullopt;
        return box;
    };
    return bounds;
}

std::optional<render::Vec3> MainWindow::vertexSnapped(const TransformSession& t) const {
    if (!t.vertexSnap || !t.viewport || !t.base) return std::nullopt;
    const render::ViewState view = t.viewport->currentView();
    const QSizeF size = t.viewport->size();
    const render::PickOptions options = pickOptions();
    const auto screen = [&](const tools::V3& p) -> std::optional<tools::Pixel> {
        const render::Vec3 n = render::mat4Transform(view.viewProj, {p[0], p[1], p[2]});
        if (n.z < 0 || n.z > 1) return std::nullopt;
        return screenOf(view, size, {p[0], p[1], p[2]});
    };
    const auto snapped = tools::vertexSnapDelta(*t.base, t.selection, screen, {t.mouse0.x(), t.mouse0.y()}, {t.mouse.x(), t.mouse.y()}, 12,
                                                [&](const std::string& e, const std::string& b) { return options.isHidden({"", e, b}); });
    if (!snapped) return std::nullopt;
    render::Vec3 d{(*snapped)[0], (*snapped)[1], (*snapped)[2]};
    if (t.axis >= 0) {   // held to one axis: only that part of the move
        const render::Vec3 along = turned(t.basis, tools::axisDir(t.axis));
        d = along * render::dot(d, along);
    }
    return d;
}

std::optional<tools::V3> MainWindow::turnPivot(const std::vector<doc::SelRef>& sels) const {
    if (tempPivot_ && !sels.empty()) return tempPivot_;
    return pivotOf(sels);
}

std::optional<tools::V3> MainWindow::pivotOf(const std::vector<doc::SelRef>& sels) const {
    if (!document_) return std::nullopt;
    const tools::PivotBounds bounds = pivotBounds();
    return tools::gizmoPivot(*document_, sels, &bounds);
}

void MainWindow::refreshGizmo(size_t index) {
    if (index >= panels_.size() || !services_.renderThread) return;
    render::ViewportWindow* vp = panels_[index].window;
    if (!vp || vp->viewportId() == 0) return;
    std::vector<render::LineVertex> lines = gizmoLinesFor(index);
    if (lines.empty() && !panels_[index].hasGizmo) return;
    panels_[index].hasGizmo = !lines.empty();
    services_.renderThread->setGizmoLines(vp->viewportId(), lines.empty() ? nullptr : std::make_shared<const std::vector<render::LineVertex>>(std::move(lines)));
}

void MainWindow::refreshGizmos() {
    for (size_t i = 0; i < panels_.size(); ++i) refreshGizmo(i);
}

} // namespace native::ui
