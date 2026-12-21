// ui/main_window_nrc -- the main window's side of the NetRadiant Custom commands (BR.2): mode keys that toggle back to Select, the selection
// commands, clone unique, paste / move to the camera, framing and the view commands. Every command says in the status line what it did.
#include "ui/main_window.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QStatusBar>

#include "render/viewport_window.h"
#include "tools/box_tool.h"
#include "tools/edit_ops.h"
#include "tools/select_ops.h"
#include "tools/transform.h"
#include "tools/visibility.h"

namespace native::ui {

namespace {

QString pressAgain(const char* key, const char* mode) { return QStringLiteral("%1: press %2 again for Select").arg(QLatin1String(mode), QLatin1String(key)); }

} // namespace

// ---- mode keys -------------------------------------------------------------------------------------------------------------------------

void MainWindow::toggleBrushTool() {
    if (tool_ == Tool::Box) {
        setTool(Tool::Select);
        statusBar()->showMessage(QStringLiteral("Select tool"), 3000);
        return;
    }
    if (clipperActive()) stopClipper(QString());
    setTool(Tool::Box);
    statusBar()->showMessage(pressAgain("B", "Brush tool"), 4000);
}

bool MainWindow::componentMode(tools::mesh::SelMode element) {
    if (meshMode() && meshElement() == element) {
        leaveMeshMode();
        statusBar()->showMessage(QStringLiteral("Select tool"), 3000);
        return true;
    }
    if (clipperActive()) stopClipper(QString());
    if (!meshMode() && !enterMeshMode()) return false;
    setMeshElement(element);
    const bool vertex = element == tools::mesh::SelMode::Vertex, edge = element == tools::mesh::SelMode::Edge;
    statusBar()->showMessage(pressAgain(vertex ? "V" : edge ? "E" : "F", vertex ? "Drag vertices" : edge ? "Drag edges" : "Drag faces"), 4000);
    return true;
}

bool MainWindow::flipClipper() {
    if (!clip_) return false;
    if (clip_->pts.size() < 2) {
        statusBar()->showMessage(QStringLiteral("Clipper: place at least two points first"), 4000);
        return false;
    }
    std::swap(clip_->pts[0], clip_->pts[1]);   // the plane faces the other way: Enter now cuts the other side
    emit toolLineChanged();
    refreshGizmos();
    statusBar()->showMessage(QStringLiteral("Clipper: flipped"), 3000);
    return true;
}

// ---- selection ---------------------------------------------------------------------------------------------------------------------------

bool MainWindow::selectRelated(bool connected) {
    if (!document_ || meshMode() || selection_->empty()) return false;
    const std::vector<doc::SelRef> found = tools::pruneHidden(
        *document_, connected ? tools::connectedItems(*document_, selection_->items()) : tools::expandedToEntities(*document_, selection_->items()), hide_);
    if (found.empty()) return false;
    selection_->selectMany(*document_, found);
    refreshOutline();
    const size_t entities = tools::selectedEntityIds(*document_, found).size();
    statusBar()->showMessage(connected ? QStringLiteral("Selected %1 connected entit%2").arg(entities).arg(entities == 1 ? "y" : "ies")
                                       : QStringLiteral("Expanded to %1 entit%2").arg(entities).arg(entities == 1 ? "y" : "ies"),
                             4000);
    return true;
}

bool MainWindow::duplicateUniqueSelected() {
    if (!document_ || selection_->empty()) return false;
    return applyEdit(tools::duplicateUnique(document_, selection_->items()));
}

bool MainWindow::moveSelectedToLastEntity() {
    if (!document_ || selection_->empty()) return false;
    return applyEdit(tools::moveSelectionToEntity(document_, selection_->items()));
}

bool MainWindow::connectSelected() {
    if (!document_ || selection_->empty()) return false;
    return applyEdit(tools::connectEntities(document_, selection_->items()), false);
}

// ---- the camera's place --------------------------------------------------------------------------------------------------------------

namespace {

// The offset (snapped to `step`) that brings the middle of `sels` to `to`.
std::optional<tools::V3> offsetTo(const doc::DocumentVersion& d, const std::vector<doc::SelRef>& sels, const render::Vec3& to, double step) {
    tools::V3 lo, hi;
    if (!tools::itemBounds(d, sels, lo, hi)) return std::nullopt;
    tools::V3 off{};
    for (int i = 0; i < 3; ++i) off[static_cast<size_t>(i)] = tools::snapTo(to[i] - (lo[static_cast<size_t>(i)] + hi[static_cast<size_t>(i)]) / 2, step);
    return off;
}

} // namespace

bool MainWindow::moveSelectionToCamera() {
    if (!document_ || meshMode() || transforming()) return false;
    const std::vector<doc::SelRef> sels = transformSelection();
    if (sels.empty()) return false;
    render::ViewportWindow* vp = activeViewport();
    const double step = render::snapStep(vp ? vp->rig().settings() : render::ViewportSettings{});
    const auto off = offsetTo(*document_, sels, placementPoint(""), step);
    if (!off) return false;
    const auto after = tools::transformSelections(document_, sels, tools::translateBy(*off), false, 0, uvLock_, entityDefinitions());
    if (!after || after == document_ || !commitEdit("Move to camera", after)) return false;
    statusBar()->showMessage(QStringLiteral("Moved to the camera"), 3000);
    return true;
}

bool MainWindow::pasteAtCamera() {
    if (!document_) return false;
    const QClipboard* cb = QGuiApplication::clipboard();
    const auto payload = cb ? tools::parseClipboard(cb->text().toStdString()) : std::nullopt;
    if (!payload) {
        statusBar()->showMessage(QStringLiteral("Paste: the clipboard holds no copied editor items"), 4000);
        return false;
    }
    tools::EditResult r = tools::pasteInto(document_, *payload);
    if (r.ok()) {
        render::ViewportWindow* vp = activeViewport();
        const double step = render::snapStep(vp ? vp->rig().settings() : render::ViewportSettings{});
        if (const auto off = offsetTo(*r.version, r.select, placementPoint(""), step)) {
            const auto moved = tools::transformSelections(r.version, r.select, tools::translateBy(*off), false, 0, uvLock_, entityDefinitions());
            if (moved) r.version = moved;
        }
        r.label = "Paste at camera";
    }
    return applyEdit(r);
}

// ---- framing and views -------------------------------------------------------------------------------------------------------------------

bool MainWindow::frameItems(bool selectedOnly) {
    if (!document_) return false;
    const std::vector<doc::SelRef> items = selectedOnly ? selection_->items() : tools::pruneHidden(*document_, tools::selectableItems(*document_), hide_);
    tools::V3 lo, hi;
    if (items.empty() || !tools::itemBounds(*document_, items, lo, hi)) {
        statusBar()->showMessage(selectedOnly ? QStringLiteral("Frame selection: nothing is selected") : QStringLiteral("Frame all: the map is empty"), 3000);
        return false;
    }
    for (int i = 0; i < 3; ++i) {   // a point entity alone: a box of two metres around it
        const size_t a = static_cast<size_t>(i);
        if (hi[a] - lo[a] < 2) {
            const double mid = (lo[a] + hi[a]) / 2;
            lo[a] = mid - 1;
            hi[a] = mid + 1;
        }
    }
    for (const ViewportPanel& panel : panels_) {
        panel.window->rig().frame({lo[0], lo[1], lo[2]}, {hi[0], hi[1], hi[2]});
        panel.window->viewChanged();
    }
    statusBar()->showMessage(selectedOnly ? QStringLiteral("Framed the selection") : QStringLiteral("Framed the map"), 2000);
    return true;
}

void MainWindow::nextViewport() {
    if (panels_.size() < 2) {
        statusBar()->showMessage(QStringLiteral("There is one viewport (View > Layout shows more)"), 3000);
        return;
    }
    const size_t next = (static_cast<size_t>(active_) + 1) % panels_.size();
    setActiveViewport(next);
    if (panels_[next].window) panels_[next].window->requestActivate();
}

void MainWindow::cycleCameraMode(int step) {
    render::ViewportWindow* vp = activeViewport();
    if (!vp) return;
    static const render::CameraMode modes[] = {render::CameraMode::Fly, render::CameraMode::Orbit, render::CameraMode::Top, render::CameraMode::Front,
                                               render::CameraMode::Side};
    static const char* names[] = {"Fly", "Orbit", "Top", "Front", "Side"};
    int at = 0;
    for (int i = 0; i < 5; ++i)
        if (modes[i] == vp->rig().mode()) at = i;
    at = ((at + step) % 5 + 5) % 5;
    vp->setCameraMode(modes[at]);
    statusBar()->showMessage(QStringLiteral("Camera: %1").arg(QLatin1String(names[at])), 2000);
}

void MainWindow::toggleFullScreen() {
    if (isFullScreen()) showNormal();
    else showFullScreen();
}

} // namespace native::ui
