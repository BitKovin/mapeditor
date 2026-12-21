// ui/main_window_box -- the box / shape tool of the main window (T4.2) and the tool state (select or box, the shape and its parameters).
// Press on a surface (or on the ground when the ray hits nothing) and drag: a rectangle on that plane. Release, move the pointer to set the height, click to
// finish (Shift = square, then cube; Esc or the right button cancel). The result is one undo step ("Draw box", "Draw stairs" ...) and gets selected.
#include <QKeyEvent>
#include <QApplication>
#include <QGuiApplication>
#include <QStatusBar>

#include <algorithm>
#include <cmath>

#include "core/document.h"
#include "doc/edit.h"
#include "doc/selection.h"
#include "render/picking.h"
#include "render/render_thread.h"
#include "render/viewport_window.h"
#include <core/entity_class.h>
#include "tools/face_prism.h"
#include "tools/outline.h"
#include "tools/entity_edit.h"
#include "tools/gizmo.h"
#include "tools/shapes.h"
#include "ui/box_drawing.h"
#include "ui/input_adapter.h"
#include "ui/main_window.h"
#include "tools/parametric.h"
#include "ui/view_helpers.h"

namespace native::ui {

namespace {

bool shiftHeld() { return QGuiApplication::queryKeyboardModifiers().testFlag(Qt::ShiftModifier); }

} // namespace

// ---- the tool state ---------------------------------------------------------------------------------------------------------------------

void MainWindow::setTool(Tool tool) {
    stopUvMode();   // choosing a tool, the select tool (Q) included, leaves the UV mode
    if (tool_ == tool) return;
    if (tool != Tool::Box) cancelBox();
    if ((tool == Tool::Box || tool == Tool::Decal) && meshMode()) leaveMeshMode();   // drawing a new solid ends the mesh editing of the brush
    tool_ = tool;
    snapMarker_.reset();
    updateAltHover(nullptr, std::nullopt, false);   // the preview belongs to the select tool
    refreshGizmos();
    emit toolChanged();
    refreshCursorUnderPointer();   // DX.1: the cursor follows the new tool
}

void MainWindow::setShape(tools::ShapeId shape) {
    shape_ = shape;
    setTool(Tool::Box);
    emit toolChanged();
    updateBoxPreview();
}

void MainWindow::setShapeParams(const tools::ShapeParams& params) {
    shapeParams_ = params;
    shapeParams_.turn &= 3;
    updateBoxPreview();
    emit toolChanged();
}

void MainWindow::turnShape(int quarterTurns) {
    tools::ShapeParams p = shapeParams_;
    p.turn = ((p.turn + quarterTurns) % 4 + 4) % 4;
    setShapeParams(p);
}

// ---- the decal tool ----------------------------------------------------------------------------------------------------------------------

void MainWindow::setDecalParams(const DecalParams& params) {
    DecalParams p = params;
    const auto clampSize = [](double v) { return std::clamp(v, 0.05, 50.0); };
    p.width = clampSize(p.width);
    p.height = clampSize(p.height);
    p.depth = std::clamp(p.depth, 0.05, 10.0);
    if (p == decalParams_) return;
    decalParams_ = p;
    emit toolChanged();
}

bool MainWindow::placeDecalAt(render::ViewportWindow* vp, QPointF p) {
    if (!vp || !document_ || !picker_) return false;
    const QSizeF size = vp->size();
    if (size.width() < 1 || size.height() < 1) return false;
    const render::Ray ray = rayAt(vp->currentView(), vp->size(), p);
    const std::optional<render::PickHit> hit = picker_->pick(ray, pickOptions());
    if (!hit || hit->brushId.empty()) {
        statusBar()->showMessage(QStringLiteral("Click on a surface to place a decal"), 4000);
        return false;
    }
    return applyEdit(tools::addDecal(document_, activeTexture_, {hit->point.x, hit->point.y, hit->point.z}, {hit->normal.x, hit->normal.y, hit->normal.z}, decalParams_.width,
                                     decalParams_.height, decalParams_.depth));
}

// ---- drawing ----------------------------------------------------------------------------------------------------------------------------

bool MainWindow::drawingBox() const { return box_ != nullptr; }

void MainWindow::boxInput(render::ViewportWindow* vp, const actions::InputEvent& e) {
    using Type = actions::InputEvent::Type;
    if (!vp || !document_) return;
    const QPointF p(e.x, e.y);
    if (box_ && !box_->faces.empty()) {   // a face is being extruded: an Alt-drag ends with the release
        if (box_->viewport != vp || !box_->dragging) return;
        if (e.type == Type::MouseMove) {
            boxMove(p);
        } else if (e.type == Type::MouseRelease) {
            box_->dragging = false;
            if (std::fabs(box_->height) >= tools::kMinSize) commitBox();
        }
        return;
    }
    if (e.type == Type::MousePress) {
        if (box_) return;
        const render::ViewState view = vp->currentView();
        const render::Ray ray = rayAt(view, vp->size(), p);
        std::optional<render::PickHit> hit;
        if (picker_) hit = picker_->pick(ray, pickOptions());
        const bool alt = (e.mods & actions::kAlt) != 0;
        if (alt || e.doubleClick) {   // extrude the face under the pointer (BR.3: Alt-drag, BR.5: double click)
            if (hit && beginFaceExtrude(vp, p, *hit, alt)) return;
            if (!hit) statusBar()->showMessage(QStringLiteral("Point at a brush face to extrude it"), 4000);
            return;
        }
        if (shape_ == tools::ShapeId::Polygon || shape_ == tools::ShapeId::Points) {   // drawn point by point (BR.4); Shift: free points for a hull
            const tools::DrawPlane points = hit ? tools::planeThrough(hit->point, hit->normal) : tools::fallbackPlane(ray);
            if (beginPoints(vp, points, shape_ == tools::ShapeId::Points || (e.mods & actions::kShift) != 0))
                if (const auto first = drawPointAt(vp, p)) addDrawPoint(*first);
            return;
        }
        tools::DrawPlane plane = hit ? tools::planeThrough(hit->point, hit->normal) : tools::fallbackPlane(ray);
        if ((e.mods & actions::kCtrl) != 0)   // Ctrl: stand the drawing plane up, facing the camera
            plane = tools::uprightPlane(hit ? hit->point : plane.origin, vp->rig().active().basis().forward);
        // the start point lies on the world grid (measured along the surface), never where the click landed
        const render::Vec3 p0 = tools::snapToPlane(hit ? hit->point : tools::rayPlane(ray, plane).value_or(plane.origin), plane, render::snapStep(vp->rig().settings()));
        box_ = std::make_unique<BoxDrawing>();
        box_->viewport = vp;
        box_->plane = plane;
        box_->start = box_->current = p0;
        updateBoxPreview();
        emit toolLineChanged();
        return;
    }
    if (!box_ || box_->viewport != vp || box_->phase != BoxDrawing::Phase::Rect) return;
    if (e.type == Type::MouseMove) {
        boxMove(p);
    } else if (e.type == Type::MouseRelease) {
        const tools::Rect rect = tools::rectFromDrag(box_->plane, box_->start, box_->current, shiftHeld());
        if (std::fabs(rect.du) < tools::kMinSize || std::fabs(rect.dv) < tools::kMinSize) {   // a click without a drag (or a sliver) cancels
            cancelBox();
            return;
        }
        box_->phase = BoxDrawing::Phase::Height;
        box_->rect = rect;
        box_->height = 0;
        boxMove(p);
    }
}

// The pointer moved with the drawing in progress: phase 1 follows it on the plane, phase 2 sets the height.
void MainWindow::boxMove(QPointF p) {
    if (!box_) return;
    if (!box_->faces.empty()) {
        boxFaceMove(p);
        return;
    }
    render::ViewportWindow* vp = box_->viewport;
    const render::ViewState view = vp->currentView();
    const render::Ray ray = rayAt(view, vp->size(), p);
    const double step = render::snapStep(vp->rig().settings());
    if (box_->phase == BoxDrawing::Phase::Rect) {
        if (const auto q = tools::rayPlane(ray, box_->plane)) box_->current = tools::snapToPlane(*q, box_->plane, step);
    } else {
        const tools::Rect& r = box_->rect;
        const render::Vec3 centre = r.origin + box_->plane.u * (r.du / 2) + box_->plane.v * (r.dv / 2);
        if (const auto raw = tools::lineDistance(ray, centre, box_->plane.normal)) box_->height = tools::heightFor(*raw, r, shiftHeld(), step);
    }
    updateBoxPreview();
    emit toolLineChanged();
}

bool MainWindow::boxMouse(size_t index, const actions::InputEvent& e) {
    using Type = actions::InputEvent::Type;
    if (!box_ || index >= panels_.size()) return false;
    if (box_->phase == BoxDrawing::Phase::Outline || box_->phase == BoxDrawing::Phase::Hull) return pointsMouse(panels_[index].window, e);   // any view
    if (panels_[index].window != box_->viewport) return false;
    if (box_->phase != BoxDrawing::Phase::Height || box_->dragging) return false;   // an Alt-drag belongs to the router's hold
    if (e.type == Type::MouseMove) {
        boxMove(QPointF(e.x, e.y));
        return true;
    }
    if (e.type == Type::MousePress && e.button == 1) {   // the second click finishes the shape
        commitBox();
        return true;
    }
    if (e.type == Type::MousePress && e.button == 2) {
        cancelBox();
        return true;
    }
    return false;
}

void MainWindow::cancelBox() {
    if (!box_) return;
    box_.reset();
    updateBoxPreview();
    emit toolLineChanged();
}

bool MainWindow::commitBox() {
    if (!box_ || box_->phase != BoxDrawing::Phase::Height || !document_) return false;
    const BoxDrawing d = *box_;
    box_.reset();
    emit toolLineChanged();
    if (!d.faces.empty()) return commitExtrude(d);
    std::vector<core::Brush> brushes;
    std::string label = "Draw box";
    if (shape_ == tools::ShapeId::Box) {
        if (auto b = tools::buildBrush(tools::newId("b"), d.plane, d.rect, d.height, activeTexture_)) brushes.push_back(std::move(*b));
    } else {
        const tools::ShapeOutcome r = tools::buildShape(shape_, d.plane, d.rect, d.height, activeTexture_, shapeParams_, [] { return tools::newId("b"); }, shapeParams_.turn);
        if (!r.ok()) {
            statusBar()->showMessage(QString::fromStdString(r.error), 6000);
            updateBoxPreview();
            return false;
        }
        brushes = r.brushes;
        label = std::string("Draw ") + tools::shapeName(shape_);
    }
    updateBoxPreview();
    if (brushes.empty()) return false;
    doc::VersionEditor ed(document_);
    std::string worldId;
    for (const auto& e : document_->entities)
        if (e->typed.classname == "worldspawn") {
            worldId = e->typed.id;
            break;
        }
    if (worldId.empty()) {
        core::Entity w;
        w.id = worldId = "e_worldspawn";
        w.classname = "worldspawn";
        if (!ed.addEntity(w)) return false;
    }
    if (shape_ != tools::ShapeId::Box) {   // every part carries the record that lets the Details panel rebuild the shape
        if (!tools::parametric::addShape(ed, worldId, brushes, shape_, tools::frameOf(d.plane, d.rect, d.height), shapeParams_, shapeParams_.turn, tools::newId("s"))) {
            statusBar()->showMessage(QString::fromStdString(ed.error()), 6000);
            return false;
        }
    } else {
        for (const core::Brush& b : brushes)
            if (!ed.addBrush(worldId, b)) {
                statusBar()->showMessage(QString::fromStdString(ed.error()), 6000);
                return false;
            }
    }
    const auto after = ed.finish();
    if (!after || !commitEdit(label, after)) return false;
    std::vector<doc::SelRef> refs;
    for (const core::Brush& b : brushes) refs.push_back(doc::SelRef::brush(worldId, b.id));
    selection_->selectMany(*document_, refs);
    statusBar()->showMessage(QString::fromStdString(label), 3000);
    return true;
}

// The lines of the drawing in progress (the rectangle, then the shape or the box), for the viewport it is drawn in.
std::vector<render::LineVertex> MainWindow::boxPreviewLines(size_t panelIndex) const {
    std::vector<render::LineVertex> out;
    const bool everywhere = box_ && (box_->phase == BoxDrawing::Phase::Outline || box_->phase == BoxDrawing::Phase::Hull || !box_->points.empty());
    if (!box_ || panelIndex >= panels_.size() || (!everywhere && panels_[panelIndex].window != box_->viewport)) return out;
    std::vector<float> flat;
    if (box_->phase == BoxDrawing::Phase::Outline || box_->phase == BoxDrawing::Phase::Hull) {
        const auto line = [&flat](const render::Vec3& a, const render::Vec3& b) {
            for (const render::Vec3* q : {&a, &b}) {
                flat.push_back(static_cast<float>(q->x));
                flat.push_back(static_cast<float>(q->y));
                flat.push_back(static_cast<float>(q->z));
            }
        };
        const auto cross = [&](const render::Vec3& q, double size) {   // the marker of a point, and of where it snaps (DX.3)
            line({q.x - size, q.y, q.z}, {q.x + size, q.y, q.z});
            line({q.x, q.y - size, q.z}, {q.x, q.y + size, q.z});
            line({q.x, q.y, q.z - size}, {q.x, q.y, q.z + size});
        };
        const render::ViewportWindow* view = panels_[panelIndex].window;
        const auto sized = [&](const render::Vec3& q) { return 0.015 * std::max(0.5, view->rig().active().distanceTo(q)); };
        const std::vector<render::Vec3>& pts = box_->points;
        for (size_t i = 0; i < pts.size(); ++i) {
            cross(pts[i], sized(pts[i]));
            if (box_->phase == BoxDrawing::Phase::Outline && i + 1 < pts.size()) line(pts[i], pts[i + 1]);
            if (box_->phase == BoxDrawing::Phase::Hull)
                for (size_t j = i + 1; j < pts.size(); ++j) line(pts[i], pts[j]);
        }
        if (box_->hover) {
            cross(*box_->hover, sized(*box_->hover));
            if (box_->phase == BoxDrawing::Phase::Outline && !pts.empty()) {
                line(pts.back(), *box_->hover);
                if (pts.size() > 1) line(*box_->hover, pts.front());
            }
        }
    } else if (!box_->faces.empty()) {
        for (const BoxDrawing::Face& face : box_->faces) {
            const std::vector<float> one = tools::prismLines(face.outline, face.normal, box_->height);
            flat.insert(flat.end(), one.begin(), one.end());
        }
    } else if (box_->phase == BoxDrawing::Phase::Rect) {
        flat = tools::previewLines(box_->plane, tools::rectFromDrag(box_->plane, box_->start, box_->current, shiftHeld()), std::nullopt);
    } else if (std::fabs(box_->height) < tools::kMinSize) {
        flat = tools::previewLines(box_->plane, box_->rect, std::nullopt);
    } else {
        if (shape_ != tools::ShapeId::Box) flat = tools::shapePreviewLines(shape_, box_->plane, box_->rect, box_->height, shapeParams_, shapeParams_.turn);
        if (flat.empty()) flat = tools::previewLines(box_->plane, box_->rect, box_->height);
    }
    const uint32_t c = render::packColor(0.45f, 0.85f, 1.0f, 1.0f);
    for (size_t i = 0; i + 2 < flat.size(); i += 3) out.push_back({{flat[i], flat[i + 1], flat[i + 2]}, c});
    return out;
}

// ---- extruding faces (BR.3, BR.5) ---------------------------------------------------------------------------------------------------------

bool MainWindow::beginFaceExtrude(render::ViewportWindow* vp, QPointF p, const render::PickHit& hit, bool dragging) {
    if (!document_ || box_) return false;
    const AltFaceTarget target = altFaceFromHit(hit);
    if (!target.face) {
        statusBar()->showMessage(QString::fromStdString(target.refusal.empty() ? "Point at a brush face to extrude it" : target.refusal), 4000);
        return false;
    }
    const auto faceOf = [&](const std::string& entityId, const std::string& brushId, uint32_t faceId) -> std::optional<BoxDrawing::Face> {
        const int bi = document_->findBrush(entityId, brushId);
        const int ei = document_->findEntity(entityId);
        if (ei < 0 || bi < 0) return std::nullopt;
        const core::Brush& b = document_->entities[static_cast<size_t>(ei)]->brushes[static_cast<size_t>(bi)]->brush;
        for (const core::BrushFace& f : b.faces) {
            if (f.id != faceId || f.loop.size() < 3) continue;
            BoxDrawing::Face out{entityId, brushId, faceId, {}, b.faceNormal(f)};
            for (uint32_t i : f.loop) out.outline.push_back(b.vertices[i]);
            return out;
        }
        return std::nullopt;
    };
    const auto first = faceOf(target.face->entityId, target.face->brushId, target.face->faceId);
    if (!first) return false;
    auto d = std::make_unique<BoxDrawing>();
    d->viewport = vp;
    d->phase = BoxDrawing::Phase::Height;
    d->dragging = dragging;
    d->faces.push_back(*first);
    // the other selected faces in the same plane, when the one under the pointer is one of the selected (one prism each)
    const auto same = [&](const doc::SelRef& s) { return s.isFace() && s.entityId == first->entityId && s.brushId == first->brushId && *s.faceId == first->faceId; };
    const std::vector<doc::SelRef>& items = selection_->items();
    if (std::any_of(items.begin(), items.end(), same))
        for (const doc::SelRef& s : items) {
            if (!s.isFace() || !s.instancePath.empty() || same(s)) continue;
            const auto other = faceOf(s.entityId, s.brushId, *s.faceId);
            if (!other) continue;
            const core::Vec3 off = other->outline[0] - first->outline[0];
            const core::Vec3& n = first->normal;
            const bool parallel = other->normal.x * n.x + other->normal.y * n.y + other->normal.z * n.z > 1 - 1e-4;
            if (parallel && std::fabs(off.x * n.x + off.y * n.y + off.z * n.z) < 1e-3) d->faces.push_back(*other);
        }
    core::Vec3 c{0, 0, 0};
    for (const core::Vec3& v : first->outline) c = c + v;
    c = c * (1.0 / static_cast<double>(first->outline.size()));
    d->centre = {c.x, c.y, c.z};
    d->plane.normal = {first->normal.x, first->normal.y, first->normal.z};
    if (vp) {
        const auto t = tools::lineDistance(rayAt(vp->currentView(), vp->size(), p), d->centre, d->plane.normal);
        d->startT = t.value_or(0);
    }
    box_ = std::move(d);
    updateBoxPreview();
    emit toolLineChanged();
    statusBar()->showMessage(QStringLiteral("Extrude: move along the normal, click or Enter to finish, Esc to cancel"), 5000);
    return true;
}

void MainWindow::boxFaceMove(QPointF p) {
    render::ViewportWindow* vp = box_->viewport;
    if (!vp || !box_->typed.empty()) return;
    const auto t = tools::lineDistance(rayAt(vp->currentView(), vp->size(), p), box_->centre, box_->plane.normal);
    if (!t) return;
    const double raw = *t - box_->startT;
    const double step = render::snapStep(vp->rig().settings());
    box_->height = step > 0 && !shiftHeld() ? std::round(raw / step) * step : raw;   // Shift: free of the grid
    updateBoxPreview();
    emit toolLineChanged();
}

bool MainWindow::setExtrudeHeight(double height) {
    if (!box_ || box_->faces.empty() || !std::isfinite(height)) return false;
    box_->height = height;
    updateBoxPreview();
    emit toolLineChanged();
    return true;
}

double MainWindow::extrudeHeight() const { return box_ && !box_->faces.empty() ? box_->height : 0; }
size_t MainWindow::extrudeFaces() const { return box_ ? box_->faces.size() : 0; }

bool MainWindow::boxKey(const QKeyEvent& e, bool press) {
    if (!box_ || !press || isTextInput(QApplication::focusWidget())) return false;   // typing in a field stays there
    const bool enter = e.key() == Qt::Key_Return || e.key() == Qt::Key_Enter;
    if (box_->phase == BoxDrawing::Phase::Outline || box_->phase == BoxDrawing::Phase::Hull) {
        if (enter) {
            if (box_->phase == BoxDrawing::Phase::Hull) commitHull();
            else closeOutline(e.modifiers().testFlag(Qt::ControlModifier));
            return true;
        }
        if (e.key() != Qt::Key_Backspace) return false;
        if (!box_->points.empty()) box_->points.pop_back();
        if (box_->points.empty()) cancelBox();
        else updateBoxPreview();
        emit toolLineChanged();
        return true;
    }
    if (box_->faces.empty()) return false;
    if (enter) {
        commitBox();
        return true;
    }
    if (e.key() == Qt::Key_Backspace) {
        if (box_->typed.empty()) {   // back: to the outline's points, or to a flat base to pick another face
            if (!box_->points.empty()) {
                box_->faces.clear();
                box_->phase = BoxDrawing::Phase::Outline;
                updateBoxPreview();
                emit toolLineChanged();
            } else {
                cancelBox();
            }
            return true;
        }
        box_->typed.pop_back();
    } else {
        const QString text = e.text();
        if (text.size() != 1 || !(text[0].isDigit() || text[0] == QLatin1Char('.') || (text[0] == QLatin1Char('-') && box_->typed.empty()))) return false;
        box_->typed += text.toStdString();
    }
    bool ok = false;
    const double v = QString::fromStdString(box_->typed).toDouble(&ok);
    if (ok) setExtrudeHeight(v);
    statusBar()->showMessage(QStringLiteral("Height: ") + QString::fromStdString(box_->typed), 3000);
    return true;
}

bool MainWindow::commitExtrude(const BoxDrawing& d) {
    updateBoxPreview();
    if (!document_) return false;
    const auto refuse = [this](const std::string& why) {
        statusBar()->showMessage(QString::fromStdString(why), 6000);
        return false;
    };
    std::string worldId;
    for (const auto& e : document_->entities)
        if (e->typed.classname == "worldspawn") worldId = e->typed.id;
    const core::texplan::InfoFn info = texEnv_ ? texEnv_->infoFn() : core::texplan::InfoFn{};
    doc::VersionEditor ed(document_);
    std::vector<doc::SelRef> refs;
    if (d.faces.front().entityId.empty()) {   // an outline drawn point by point: the world, several pieces as one group
        std::vector<core::Brush> drawn;
        for (const BoxDrawing::Face& face : d.faces) {
            const auto b = tools::prismFromOutline(tools::newId("b"), face.outline, face.normal, d.height, activeTexture_);
            if (!b) return refuse("Give the new brush a height");
            drawn.push_back(*b);
        }
        return addDrawnBrushes(drawn, "Draw polygon");
    }
    for (const BoxDrawing::Face& face : d.faces) {
        const int ei = document_->findEntity(face.entityId);
        const int bi = document_->findBrush(face.entityId, face.brushId);
        if (ei < 0 || bi < 0) return refuse("That face is gone");
        const doc::EntityNode& node = *document_->entities[static_cast<size_t>(ei)];
        const tools::FacePrism r = tools::facePrism(node.brushes[static_cast<size_t>(bi)]->brush, face.faceId, d.height, tools::newId("b"), activeTexture_, info);
        if (!r.brush) return refuse(r.error);
        const bool toWorld = prefs_.extrudeToWorld && !worldId.empty();
        const std::string target = toWorld ? worldId : face.entityId;
        const std::string classname = toWorld ? std::string("worldspawn") : node.typed.classname;
        if (core::EntityClassRegistry::requiresConvexBrushes(classname) && r.brush->checkConvexSolid())
            return refuse("The face is not convex: " + classname + " brushes must be convex");
        if (!ed.addBrush(target, *r.brush)) return refuse(ed.error());
        refs.push_back(doc::SelRef::brush(target, r.brush->id));
    }
    const auto after = ed.finish();
    if (!after || !commitEdit("Extrude face", after)) return false;
    selection_->selectMany(*document_, refs);
    statusBar()->showMessage(refs.size() == 1 ? QStringLiteral("Extruded a new brush") : QStringLiteral("Extruded %1 brushes").arg(refs.size()), 3000);
    return true;
}

void MainWindow::updateBoxPreview() {
    for (size_t i = 0; i < panels_.size(); ++i) {
        refreshGizmo(i);
        refreshSizeLabels(i);   // DX.3: the dimensions of the box being drawn
    }
}

bool MainWindow::snapMarkerWanted() const {
    if (clip_) return !clip_->drag;
    return !box_ && !transform_ && (tool_ == Tool::Box || tool_ == Tool::Decal);
}

void MainWindow::updateSnapMarker(size_t index, QPointF p) {
    const bool had = snapMarker_.has_value();
    snapMarker_.reset();
    render::ViewportWindow* vp = index < panels_.size() ? panels_[index].window : nullptr;
    if (vp && document_ && snapMarkerWanted()) {
        const render::Ray ray = rayAt(vp->currentView(), vp->size(), p);
        const double step = render::snapStep(vp->rig().settings());
        std::optional<render::Vec3> at;
        tools::DrawPlane plane = tools::fallbackPlane(ray);
        double cell = 0;   // the grid cell is outlined in the 2D views
        if (clip_) {
            if (const auto q = clipperPointUnder(vp, p)) at = render::Vec3{static_cast<float>(q->x), static_cast<float>(q->y), static_cast<float>(q->z)};
        } else {
            std::optional<render::PickHit> hit;
            if (picker_) hit = picker_->pick(ray, pickOptions());
            if (tool_ == Tool::Decal) {   // a decal goes exactly where the surface is clicked
                if (hit && !hit->brushId.empty()) at = hit->point;
            } else {
                if (hit) plane = tools::planeThrough(hit->point, hit->normal);
                at = tools::snapToPlane(hit ? hit->point : tools::rayPlane(ray, plane).value_or(plane.origin), plane, step);
                if (render::isOrthoMode(vp->rig().mode())) cell = step;
            }
        }
        if (at) snapMarker_ = SnapMarker{index, tools::snapMarkerLines(*at, plane, 0.015 * std::max(0.5, static_cast<double>(vp->rig().active().distanceTo(*at))), cell)};
    }
    if (had || snapMarker_) refreshGizmos();
}

} // namespace native::ui
