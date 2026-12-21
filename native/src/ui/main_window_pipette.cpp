// ui/main_window_pipette -- the reference pipette (PG.7; shell/src/ui/viewport.ts pipetteClick): the next left click on an entity in any viewport
// hands its path to whoever asked (a target row of Details); Esc or a selection change gives up. Thread: UI thread.
#include <QStatusBar>

#include <core/derived.h>

#include "app/actions/input.h"
#include "render/picking.h"
#include "render/viewport_window.h"
#include "ui/main_window.h"
#include "ui/view_helpers.h"

namespace native::ui {

void MainWindow::startPipette(std::function<void(const std::string&)> picked) {
    pipette_ = std::move(picked);
    statusBar()->showMessage(QStringLiteral("Pipette: click an entity in a viewport (Esc cancels)"));
    refreshCursorUnderPointer();
}

void MainWindow::cancelPipette() {
    if (!pipette_) return;
    pipette_ = nullptr;
    statusBar()->showMessage(QStringLiteral("Pipette cancelled"), 3000);
    refreshCursorUnderPointer();
}

std::optional<std::string> MainWindow::pathOfHit(const render::PickHit& hit) const {
    if (hit.entityId.empty()) return std::nullopt;
    if (hit.instance.empty()) return hit.entityId;
    const auto snapshot = picker_ ? picker_->snapshot() : nullptr;   // prefab content: the path of instance ids and the entity's id in its own file
    if (!snapshot || !snapshot->prefabs) return std::nullopt;
    for (const core::ResolvedEntity& r : snapshot->prefabs->flat())
        if (r.entity.id == hit.entityId && core::instanceString(r.instancePath) == hit.instance) return hit.instance + "/" + r.sourceEntityId;
    return std::nullopt;
}

bool MainWindow::pipetteClick(const render::PickHit* hit) {
    if (!pipette_) return false;
    const std::optional<std::string> path = hit ? pathOfHit(*hit) : std::nullopt;
    bool world = false;
    if (path && hit->instance.empty() && document_) {
        const int i = document_->findEntity(*path);
        world = i >= 0 && document_->entities[static_cast<size_t>(i)]->typed.classname == "worldspawn";
    }
    if (!path || world) {
        statusBar()->showMessage(QStringLiteral("Pipette: that is not an entity - click one, or press Esc"));
        return false;
    }
    const auto picked = std::move(pipette_);
    pipette_ = nullptr;
    statusBar()->showMessage(QStringLiteral("Pipette: picked ") + QString::fromStdString(*path), 4000);
    refreshCursorUnderPointer();
    picked(*path);
    return true;
}

bool MainWindow::pipetteMouse(size_t index, const actions::InputEvent& e) {
    if (!pipette_ || e.type != actions::InputEvent::Type::MousePress || e.button != 1 || index >= panels_.size() || !panels_[index].window) return false;
    render::ViewportWindow* vp = panels_[index].window;
    std::optional<render::PickHit> hit;
    if (picker_) hit = picker_->pick(rayAt(vp->currentView(), vp->size(), QPointF(e.x, e.y)), pickOptions());
    pipetteClick(hit ? &*hit : nullptr);
    return true;   // the click belongs to the pipette either way: the selection stays
}

} // namespace native::ui
