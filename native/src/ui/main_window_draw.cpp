// ui/main_window_draw -- brushes from placed points (BR.4, box tool shapes "polygon" and "points"): an outline on the working plane that is then given a height,
// or the convex hull of free points. Points snap to brush vertices and edges, else to the grid. The geometry is tools/outline and brush_ops::hullBrush.
// Thread: UI thread.
#include <QCursor>
#include <QStatusBar>

#include <algorithm>
#include <cmath>

#include "app/actions/input.h"
#include "doc/edit.h"
#include "doc/selection.h"
#include "render/viewport_window.h"
#include "tools/box_tool.h"
#include "tools/brush_ops.h"
#include "tools/outline.h"
#include "ui/box_drawing.h"
#include "ui/main_window.h"
#include "ui/view_helpers.h"

namespace native::ui {

namespace {

constexpr double kVertexSnapPx = 10, kEdgeSnapPx = 8, kPointGrabPx = 8;

core::Vec3 vec(const render::Vec3& v) { return {v.x, v.y, v.z}; }
render::Vec3 rvec(const core::Vec3& v) { return {v.x, v.y, v.z}; }

double screenDistance(const render::ViewState& view, const QSizeF& size, const render::Vec3& world, QPointF p) {
    const tools::Pixel s = screenOf(view, size, world);
    return std::hypot(s.x - p.x(), s.y - p.y());
}

// The nearest brush vertex within reach on screen, else the nearest point of a brush edge; nullopt when none.
std::optional<render::Vec3> snapToGeometry(const doc::DocumentVersion& d, render::ViewportWindow* vp, QPointF p) {
    const render::ViewState view = vp->currentView();
    const QSizeF size = vp->size();
    const render::Ray ray = rayAt(view, size, p);
    const bool ortho = render::isOrthoMode(vp->rig().mode());
    const render::CameraBasis basis = vp->rig().active().basis();
    const render::Vec3 eye = vp->rig().active().eye();
    const auto visible = [&](const render::Vec3& w) { return ortho || render::dot(w - eye, basis.forward) > 0.05; };
    std::optional<render::Vec3> vertex, edge;
    double vertexBest = kVertexSnapPx, edgeBest = kEdgeSnapPx;
    for (const auto& e : d.entities)
        for (const auto& node : e->brushes) {
            const core::Brush& b = node->brush;
            for (const core::Vec3& v : b.vertices) {
                const render::Vec3 w = rvec(v);
                if (!visible(w)) continue;
                const double px = screenDistance(view, size, w, p);
                if (px < vertexBest) {
                    vertexBest = px;
                    vertex = w;
                }
            }
            for (const core::BrushFace& f : b.faces)
                for (size_t i = 0; i < f.loop.size(); ++i) {
                    if (f.loop[i] >= b.vertices.size() || f.loop[(i + 1) % f.loop.size()] >= b.vertices.size()) continue;
                    const render::Vec3 a = rvec(b.vertices[f.loop[i]]), c = rvec(b.vertices[f.loop[(i + 1) % f.loop.size()]]);
                    const render::Vec3 ab = c - a, ao = ray.origin - a;
                    const double abab = render::dot(ab, ab), abd = render::dot(ab, ray.dir), dd = render::dot(ray.dir, ray.dir);
                    const double denom = abab * dd - abd * abd;
                    if (abab < 1e-12 || std::fabs(denom) < 1e-12) continue;
                    const double s = std::clamp((render::dot(ab, ao) * dd - abd * render::dot(ray.dir, ao)) / denom, 0.0, 1.0);
                    const render::Vec3 on = a + ab * s;
                    if (!visible(on)) continue;
                    const double px = screenDistance(view, size, on, p);
                    if (px < edgeBest) {
                        edgeBest = px;
                        edge = on;
                    }
                }
        }
    return vertex ? vertex : edge;
}

} // namespace

// The point a click at `p` places: snapped to geometry or the grid; in an outline it lies on the working plane.
std::optional<render::Vec3> MainWindow::drawPointAt(render::ViewportWindow* vp, QPointF p) const {
    if (!box_ || !vp || !document_) return std::nullopt;
    const render::Ray ray = rayAt(vp->currentView(), vp->size(), p);
    const double step = render::snapStep(vp->rig().settings());
    const std::optional<render::Vec3> geometry = snapToGeometry(*document_, vp, p);
    const bool hull = box_->phase == BoxDrawing::Phase::Hull;
    if (!hull) {
        const tools::DrawPlane& plane = box_->plane;
        if (geometry) return *geometry - plane.normal * render::dot(*geometry - plane.origin, plane.normal);
        const auto on = tools::rayPlane(ray, plane);
        if (!on) return std::nullopt;
        return tools::snapToPlane(*on, plane, step);
    }
    if (geometry) return geometry;
    std::optional<render::PickHit> hit;
    if (picker_) hit = picker_->pick(ray, pickOptions());
    if (hit) return tools::snapToPlane(hit->point, tools::planeThrough(hit->point, hit->normal), step);
    // in the air: the plane facing the camera at the depth of the first point (the grid plane before there is one)
    tools::DrawPlane facing = tools::fallbackPlane(ray);
    if (!box_->points.empty()) facing = tools::planeThrough(box_->points.front(), vp->rig().active().basis().forward * -1.0);
    const auto on = tools::rayPlane(ray, facing);
    if (!on) return std::nullopt;
    return tools::snapToPlane(*on, facing, step);
}

bool MainWindow::beginPoints(render::ViewportWindow* vp, const tools::DrawPlane& plane, bool hull) {
    if (!document_ || box_) return false;
    box_ = std::make_unique<BoxDrawing>();
    box_->viewport = vp;
    box_->plane = plane;
    box_->phase = hull ? BoxDrawing::Phase::Hull : BoxDrawing::Phase::Outline;
    updateBoxPreview();
    emit toolLineChanged();
    return true;
}

bool MainWindow::addDrawPoint(const render::Vec3& point) {
    if (!box_ || (box_->phase != BoxDrawing::Phase::Outline && box_->phase != BoxDrawing::Phase::Hull)) return false;
    for (const render::Vec3& q : box_->points)
        if (render::length(q - point) < 1e-4) return false;
    box_->points.push_back(point);
    updateBoxPreview();
    emit toolLineChanged();
    return true;
}

size_t MainWindow::drawPoints() const { return box_ ? box_->points.size() : 0; }

bool MainWindow::closeOutline(bool split) {
    if (!box_ || box_->phase != BoxDrawing::Phase::Outline) return false;
    const tools::DrawPlane& plane = box_->plane;
    std::vector<tools::Point2> flat;
    for (const render::Vec3& q : box_->points) flat.push_back({render::dot(q - plane.origin, plane.u), render::dot(q - plane.origin, plane.v)});
    const std::string problem = tools::outlineProblem(flat, !split);
    if (!problem.empty()) {
        statusBar()->showMessage(QString::fromStdString(problem), 6000);
        return false;
    }
    std::vector<std::vector<tools::Point2>> pieces = split && !tools::isConvexOutline(flat) ? tools::splitConvex(flat) : std::vector<std::vector<tools::Point2>>{flat};
    if (pieces.empty()) {
        statusBar()->showMessage(QStringLiteral("The outline could not be split"), 6000);
        return false;
    }
    box_->faces.clear();
    render::Vec3 centre{0, 0, 0};
    size_t n = 0;
    for (const std::vector<tools::Point2>& piece : pieces) {
        BoxDrawing::Face face;
        face.normal = vec(plane.normal);
        for (const tools::Point2& q : piece) {
            const render::Vec3 w = plane.origin + plane.u * q[0] + plane.v * q[1];
            face.outline.push_back(vec(w));
            centre = centre + w;
            ++n;
        }
        box_->faces.push_back(std::move(face));
    }
    box_->centre = centre * (1.0 / static_cast<double>(n));
    box_->phase = BoxDrawing::Phase::Height;
    box_->height = 0;
    box_->hover.reset();
    box_->typed.clear();
    if (box_->viewport) {
        const QPointF p = QPointF(box_->viewport->mapFromGlobal(QCursor::pos()));
        box_->startT = tools::lineDistance(rayAt(box_->viewport->currentView(), box_->viewport->size(), p), box_->centre, plane.normal).value_or(0);
    }
    updateBoxPreview();
    emit toolLineChanged();
    statusBar()->showMessage(pieces.size() > 1 ? QStringLiteral("Split into %1 convex pieces: now the height").arg(pieces.size()) : QStringLiteral("Outline closed: now the height"), 4000);
    return true;
}

bool MainWindow::commitHull() {
    if (!box_ || box_->phase != BoxDrawing::Phase::Hull || !document_) return false;
    std::vector<core::Vec3> points;
    for (const render::Vec3& q : box_->points) points.push_back(vec(q));
    auto brush = tools::hullBrush(points, activeTexture_);
    if (!brush) {
        statusBar()->showMessage(QStringLiteral("Place at least four points that are not all in one plane"), 6000);
        return false;
    }
    brush->id = tools::newId("b");
    box_.reset();
    updateBoxPreview();
    emit toolLineChanged();
    return addDrawnBrushes({*brush}, "Draw hull");
}

// New brushes from the drawing tools: into the world (made when there is none), several as one func_group; one undo step, selected.
bool MainWindow::addDrawnBrushes(const std::vector<core::Brush>& brushes, const std::string& label) {
    if (!document_ || brushes.empty()) return false;
    doc::VersionEditor ed(document_);
    std::string owner;
    if (brushes.size() > 1) {
        core::Entity group;
        group.id = owner = tools::newEntityId("func_group");
        group.classname = "func_group";
        if (!ed.addEntity(group)) return false;
    } else {
        for (const auto& e : document_->entities)
            if (e->typed.classname == "worldspawn") owner = e->typed.id;
        if (owner.empty()) {
            core::Entity world;
            world.id = owner = "e_worldspawn";
            world.classname = "worldspawn";
            if (!ed.addEntity(world)) return false;
        }
    }
    for (const core::Brush& b : brushes)
        if (!ed.addBrush(owner, b)) {
            statusBar()->showMessage(QString::fromStdString(ed.error()), 6000);
            return false;
        }
    const auto after = ed.finish();
    if (!after || !commitEdit(label, after)) return false;
    std::vector<doc::SelRef> refs;
    for (const core::Brush& b : brushes) refs.push_back(doc::SelRef::brush(owner, b.id));
    selection_->selectMany(*document_, refs);
    statusBar()->showMessage(QString::fromStdString(label), 3000);
    return true;
}

// The pointer while points are placed: a click adds (or closes on the first point), a placed point of a hull can be dragged (Alt: along the view ray).
bool MainWindow::pointsMouse(render::ViewportWindow* vp, const actions::InputEvent& e) {
    using Type = actions::InputEvent::Type;
    if (!box_ || !vp) return false;
    const QPointF p(e.x, e.y);
    const bool hull = box_->phase == BoxDrawing::Phase::Hull;
    if (e.type == Type::MouseMove) {
        if (box_->dragPoint >= 0 && static_cast<size_t>(box_->dragPoint) < box_->points.size()) {
            const render::Ray ray = rayAt(vp->currentView(), vp->size(), p);
            render::Vec3& q = box_->points[static_cast<size_t>(box_->dragPoint)];
            if ((e.mods & actions::kAlt) != 0) {   // along the view ray: up = further
                q = box_->dragOrigin + ray.dir * (box_->dragDepth * (1.0 + (box_->dragY - p.y()) / 200.0));
            } else {
                const tools::DrawPlane facing = tools::planeThrough(q, vp->rig().active().basis().forward * -1.0);
                if (const auto on = tools::rayPlane(ray, facing)) q = tools::snapToPlane(*on, facing, render::snapStep(vp->rig().settings()));
            }
            updateBoxPreview();
            return true;
        }
        box_->hover = drawPointAt(vp, p);
        updateBoxPreview();
        return false;   // a camera drag still gets the move
    }
    if (e.type == Type::MouseRelease && box_->dragPoint >= 0) {
        box_->dragPoint = -1;
        return true;
    }
    if (e.type != Type::MousePress || e.button != 1) return false;
    const render::ViewState view = vp->currentView();
    for (size_t i = 0; i < box_->points.size(); ++i) {
        if (screenDistance(view, vp->size(), box_->points[i], p) > kPointGrabPx) continue;
        if (!hull && i == 0 && box_->points.size() >= 3) {
            box_->viewport = vp;
            closeOutline(false);
        } else if (hull) {
            const render::Ray ray = rayAt(view, vp->size(), p);
            box_->dragPoint = static_cast<int>(i);
            box_->dragOrigin = ray.origin;
            box_->dragDepth = render::dot(box_->points[i] - ray.origin, ray.dir);
            box_->dragY = p.y();
        }
        return true;
    }
    if (const auto q = drawPointAt(vp, p)) addDrawPoint(*q);
    return true;
}

} // namespace native::ui
