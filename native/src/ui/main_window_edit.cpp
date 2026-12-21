// ui/main_window_edit -- delete, duplicate, group, the clipboard and hiding in the main window (T4.3): the document edits come from tools/edit_ops (one undo step each),
// the hide state from tools/visibility. The OS clipboard carries the Shell's clipboard JSON, so both editors paste each other's copies.
#include <QClipboard>
#include <QCursor>
#include <QGuiApplication>
#include <DockWidget.h>

#include <QAction>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QTimer>
#include <QSettings>
#include <QStatusBar>
#include <QStringList>

#include <algorithm>
#include <optional>
#include <cmath>
#include <filesystem>

#include <nlohmann/json.hpp>

#include "core/profile.h"
#include "doc/io.h"
#include "doc/level_settings.h"
#include "tools/context_menu.h"
#include "tools/door_angles.h"
#include "tools/entity_edit.h"
#include "tools/texturing/face_edit.h"
#include "ui/app_actions.h"
#include "render/viewport_window.h"
#include "doc/selection.h"
#include "tools/prefabize.h"
#include "tools/select_ops.h"
#include "render/picking.h"
#include "render/render_thread.h"
#include "ui/hide_dialog.h"
#include "ui/main_window.h"
#include "tools/prefab_inner.h"
#include "ui/view_helpers.h"
#include "graph/graph_panel.h"

namespace native::ui {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

} // namespace

// ---- edits ---------------------------------------------------------------------------------------------------------------------------

bool MainWindow::applyEdit(const tools::EditResult& r, bool selectResult) {
    if (!r.ok()) {
        if (!r.error.empty()) {
            statusBar()->showMessage(qs(r.error), 6000);
            toast(qs(r.error), true);
        }
        return false;
    }
    if (!commitEdit(r.label, r.version)) return false;
    if (selectResult) {
        if (r.select.empty()) selection_->clear();
        else selection_->selectMany(*document_, r.select);
    }
    statusBar()->showMessage(qs(r.label), 3000);
    return true;
}

bool MainWindow::convertDoorAngles() {
    if (!document_ || !entityDefs_) return false;
    const std::vector<std::string> doors = tools::doorsWithAngleTurns(*document_, entityDefs_.get());
    if (doors.empty()) return false;
    if (!applyEdit(tools::convertDoorAngles(document_, entityDefs_.get()), false)) return false;   // the selection stays
    statusBar()->showMessage(QStringLiteral("Converted %1 door(s)").arg(static_cast<qulonglong>(doors.size())), 6000);
    return true;
}

bool MainWindow::deleteSelected() {
    if (!document_ || selection_->empty()) return false;
    const std::vector<doc::SelRef> items = selection_->items();
    if (std::all_of(items.begin(), items.end(), tools::isInner)) {   // DX.18b: deleted in this instance only, one undo step
        tools::EditResult all;
        all.version = document_;
        for (const doc::SelRef& s : items) {
            const tools::EditResult r = tools::deleteInner(all.version, s.instancePath.front(), tools::innerPath(s));
            if (r.version) all.version = r.version;
            all.select = {doc::SelRef::instance(s.instancePath.front())};
        }
        if (all.version == document_) return false;
        all.label = "Delete in instance";
        return applyEdit(all);
    }
    return applyEdit(tools::deleteSelection(document_, items));
}

bool MainWindow::canSelectItems() const {
    return document_ && !meshMode() && !transforming() && !knifing() && !clipperActive() && !box_;
}

bool MainWindow::canNudge() const { return canSelectItems() && !transformSelection().empty(); }

bool MainWindow::selectSimilar(const std::string& kind) {
    if (!document_ || meshMode()) return false;
    const tools::SimilarKind k = kind == "texture" ? tools::SimilarKind::Texture : kind == "prefab" ? tools::SimilarKind::Prefab : tools::SimilarKind::Class;
    const tools::SimilarSelect r = tools::selectSimilar(*document_, selection_->items(), k);
    statusBar()->showMessage(qs(r.message), 5000);
    if (r.found.empty()) return false;
    const std::vector<doc::SelRef> shown = tools::pruneHidden(*document_, r.found, hide_);
    if (shown.empty()) return false;
    selection_->selectMany(*document_, shown);
    refreshOutline();
    return true;
}

bool MainWindow::selectCoplanar(bool wholeMap, const std::optional<doc::SelRef>& clicked, render::ViewportWindow* vp) {
    if (!document_ || !selection_ || meshMode()) return false;
    std::vector<doc::SelRef> faces;   // what is selected as faces stays
    for (const doc::SelRef& s : selection_->items())
        if (s.isFace() && s.instancePath.empty()) faces.push_back(s);
    std::vector<doc::SelRef> seeds = faces;
    if (clicked) {
        seeds = {*clicked};
    } else if (seeds.empty() && vp && picker_ && vp->width() > 0 && vp->height() > 0) {
        const QPointF p = QPointF(vp->mapFromGlobal(QCursor::pos()));
        const auto hit = picker_->pick(rayAt(vp->currentView(), vp->size(), p), pickOptions());
        if (hit && hit->faceId && hit->instance.empty() && !hit->pointEntity) seeds = {doc::SelRef::face(hit->entityId, hit->brushId, *hit->faceId)};
    }
    const std::vector<doc::SelRef> found = tools::pruneHidden(*document_, tools::coplanarFaces(*document_, seeds, wholeMap), hide_);
    if (found.empty()) {
        statusBar()->showMessage(QStringLiteral("Select coplanar: select a face (Shift+click) or point at one"), 5000);
        return false;
    }
    for (const doc::SelRef& s : found)
        if (std::find(faces.begin(), faces.end(), s) == faces.end()) faces.push_back(s);
    selection_->selectMany(*document_, faces);
    refreshOutline();
    refreshGizmos();
    statusBar()->showMessage(QString("%1 coplanar face%2 selected%3").arg(faces.size()).arg(faces.size() == 1 ? "" : "s").arg(wholeMap ? " (whole map)" : ""), 4000);
    return true;
}

bool MainWindow::selectAllItems() {
    if (!document_ || meshMode()) return false;
    const std::vector<doc::SelRef> all = tools::filterRefs(*document_, tools::pruneHidden(*document_, tools::selectableItems(*document_), hide_), selectFilter_);
    if (all.empty()) {
        statusBar()->showMessage(QStringLiteral("Nothing to select"), 3000);
        return false;
    }
    selection_->selectMany(*document_, all);
    statusBar()->showMessage(QString("Selected %1 item%2").arg(all.size()).arg(all.size() == 1 ? "" : "s"), 3000);
    return true;
}

bool MainWindow::invertSelectionItems() {
    if (!document_ || meshMode()) return false;
    const std::vector<doc::SelRef> rest = tools::pruneHidden(*document_, tools::invertedItems(*document_, selection_->items()), hide_);
    if (rest.empty()) {
        statusBar()->showMessage(QStringLiteral("Everything was selected"), 3000);
        return false;
    }
    selection_->selectMany(*document_, rest);
    statusBar()->showMessage(QString("Selected %1 item%2").arg(rest.size()).arg(rest.size() == 1 ? "" : "s"), 3000);
    return true;
}

bool MainWindow::deselectAll() {
    if (!selection_ || selection_->empty()) return false;
    // from inside an instance, one step out first: back to the instance (DX.18b)
    if (const doc::SelRef* primary = selection_->primary(); primary && tools::isInner(*primary)) selection_->select(doc::SelRef::instance(primary->instancePath.front()));
    else selection_->clear();
    return true;
}

bool MainWindow::nudgeSelected(const std::string& key, bool fine) {
    if (!document_ || meshMode() || transforming()) return false;
    const std::vector<doc::SelRef> sels = transformSelection();
    if (sels.empty()) return false;
    render::ViewportWindow* vp = activeViewport();
    const render::CameraBasis b = vp ? vp->rig().active().basis() : render::CameraBasis{{1, 0, 0}, {0, 1, 0}, {0, 0, -1}};
    // looking straight down / up (top and bottom views): the screen's up is the forward of the ground
    const render::Vec3 fwd = std::fabs(b.forward.y) > 0.7 ? b.up : b.forward;
    tools::V3 dir = tools::nudgeDirection(key, {b.right.x, b.right.y, b.right.z}, {fwd.x, fwd.y, fwd.z});
    if (dir[0] == 0 && dir[1] == 0 && dir[2] == 0) return false;
    double step = vp ? render::snapStep(vp->rig().settings()) : 0.25;
    if (step <= 0) step = 0.25;
    if (fine) step /= 8;
    for (double& c : dir) c *= step;
    const auto after = tools::transformSelections(document_, sels, tools::translateBy(dir), false, uvLock_, entityDefinitions());
    if (!after || after == document_) return false;
    if (!commitEdit("Nudge", after)) return false;
    statusBar()->showMessage(QString("Nudged %1 m").arg(step), 2000);
    return true;
}

bool MainWindow::duplicateSelected() {
    if (!document_ || selection_->empty()) return false;
    return applyEdit(tools::duplicateSelection(document_, selection_->items()));
}

bool MainWindow::groupSelected() {
    if (!document_ || selection_->empty()) return false;
    return applyEdit(tools::makeEntityFromSelection(document_, selection_->items(), "func_group"));
}

bool MainWindow::ungroupSelected() {
    if (!document_ || selection_->empty()) return false;
    return applyEdit(tools::moveSelectionToWorld(document_, selection_->items()));
}

bool MainWindow::makeEntitySelected(const std::string& classname) {
    if (!document_ || selection_->empty()) return false;
    return applyEdit(tools::makeEntityFromSelection(document_, selection_->items(), classname));
}

namespace {

// The axis a normal points along (0 = x, 1 = y, 2 = z): the surface's own axis, the one an entity is not snapped on.
int dominantAxis(const render::Vec3& n) {
    const double ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
    if (ax >= ay && ax >= az) return 0;
    return ay >= az ? 1 : 2;
}

} // namespace

void MainWindow::rememberAddClass(const std::string& classname) {
    recentAddClasses_.erase(std::remove(recentAddClasses_.begin(), recentAddClasses_.end(), classname), recentAddClasses_.end());
    recentAddClasses_.insert(recentAddClasses_.begin(), classname);
    if (recentAddClasses_.size() > 5) recentAddClasses_.resize(5);
    if (!services_.settings) return;
    QStringList list;
    for (const std::string& c : recentAddClasses_) list << QString::fromStdString(c);
    services_.settings->setValue("edit/recentAddClasses", list);
}

bool MainWindow::addEntityAt(const std::string& classname, const std::optional<render::Ray>& ray) {
    if (!document_) {
        statusBar()->showMessage(QStringLiteral("Open a map first"), 4000);
        return false;
    }
    if (classname.empty()) {
        statusBar()->showMessage(QStringLiteral("Add entity: no class was chosen"), 4000);
        return false;
    }
    // the grid of the viewport the right-click belonged to, else the active one, else the default (0.5 m, snapping on: the offscreen tests have no viewport)
    render::ViewportWindow* vp = addAtViewport_ ? addAtViewport_.data() : activeViewport();
    const double step = render::snapStep(vp ? vp->rig().settings() : render::ViewportSettings{});
    const core::EntClass* cls = entityDefs_ ? entityDefs_->find(classname) : nullptr;
    const bool brushClass = cls && cls->kind == core::EntClass::Kind::Group;
    render::Vec3 normal{0, 1, 0};
    if (brushClass && selection_ && !selection_->empty()) {   // the selected brushes become the entity (Make entity)
        size_t brushes = 0;
        for (const doc::SelRef& sel : selection_->items()) {
            if (!sel.brushId.empty()) ++brushes;
            else {
                const int ei = document_->findEntity(sel.entityId);
                if (ei >= 0) brushes += document_->entities[static_cast<size_t>(ei)]->brushes.size();
            }
        }
        if (!makeEntitySelected(classname)) return false;
        rememberAddClass(classname);
        statusBar()->showMessage(QString("Made %1 from %2 brush%3").arg(qs(classname)).arg(brushes).arg(brushes == 1 ? QString() : QStringLiteral("es")), 3000);
        return true;
    }
    if (brushClass) {   // no brushes selected: a box brush of the active texture in a new entity of that class
        const render::Vec3 point = placementPoint("", ray ? &*ray : nullptr, &normal);
        const double size = step > 0.25 ? 4 * step : 1.0;   // four grid cells when the grid is coarse, else a metre
        const int dom = dominantAxis(normal);
        render::Vec3 o = point;
        for (int i = 0; i < 3; ++i)
            if (i != dom) o[i] = tools::snapTo(o[i], step);
        for (int i = 0; i < 3; ++i) {   // the box rests on the surface: half of it on the side the normal points to
            if (normal[i] > 0.5) o[i] += size / 2;
            else if (normal[i] < -0.5) o[i] -= size / 2;
        }
        const core::Vec3 lo{o.x - size / 2, o.y - size / 2, o.z - size / 2}, hi{o.x + size / 2, o.y + size / 2, o.z + size / 2};
        if (!applyEdit(tools::addBrushEntity(document_, classname, lo, hi, activeTexture()))) return false;
    } else {   // a point class: a point entity resting on the surface, snapped to the grid on the axes the surface does not face along
        const render::Vec3 o = placementPoint(classname, ray ? &*ray : nullptr, &normal);
        const int dom = dominantAxis(normal);
        render::Vec3 p = o;
        for (int i = 0; i < 3; ++i)
            if (i != dom) p[i] = tools::snapTo(p[i], step);
        if (!applyEdit(tools::addPointEntity(document_, classname, {p.x, p.y, p.z}))) return false;
    }
    rememberAddClass(classname);
    statusBar()->showMessage(QString("Added %1").arg(qs(classname)), 3000);
    return true;
}

void MainWindow::showProperties() {
    if (!detailsDock_) return;
    detailsDock_->toggleView(true);
    detailsDock_->setAsCurrentTab();
}

bool MainWindow::surfaceOnto(bool flow, const tools::tex::FaceRef& to) {
    const auto from = selectedFaceRef();
    if (!document_ || !from) {
        statusBar()->showMessage(QStringLiteral("Select the face to copy from first"), 4000);
        return false;
    }
    const tools::tex::InfoFn info = textureInfo();
    return applyBrushEdit(flow ? tools::tex::flowTexture(document_, *from, to, info) : tools::tex::copySurface(document_, *from, to, info));
}

std::unique_ptr<QMenu> MainWindow::buildContextMenu(render::ViewportWindow* vp, QPointF p) {
    if (!vp || !document_ || !picker_ || transforming() || knifing() || clipperActive() || box_) return nullptr;
    addAtRay_.reset();
    addAtViewport_.clear();
    std::optional<render::PickHit> hit;
    if (!meshMode()) {
        const QSizeF size = vp->size();
        if (size.width() < 1 || size.height() < 1) return nullptr;
        const render::Ray ray = render::rayThrough(vp->currentView().viewProj, p.x() / size.width() * 2.0 - 1.0, p.y() / size.height() * 2.0 - 1.0);
        hit = picker_->pick(ray, pickOptions());
        addAtRay_ = ray;   // where "Add entity" of this menu puts the new entity
        addAtViewport_ = vp;
    } else if (!meshTarget()) {
        return nullptr;
    }
    return contextMenuOf(contextEntries(hit), vp);
}

std::vector<tools::MenuEntry> MainWindow::contextEntries(const std::optional<render::PickHit>& hit) {
    if (meshMode()) return tools::meshContextMenu();
    const auto face = selectedFaceRef();
    if (face && hit && hit->faceId && hit->instance.empty() && !hit->pointEntity &&
        !(hit->entityId == face->entityId && hit->brushId == face->brushId && *hit->faceId == face->faceId)) {
        // a face is selected and another face is right-clicked: offer to copy onto it (the selection stays, so it can be pasted again)
        std::vector<tools::MenuEntry> surface = tools::surfaceContextMenu(hit->entityId, hit->brushId, *hit->faceId);
        const std::vector<tools::MenuEntry> more = tools::coplanarContextMenu(hit->entityId, hit->brushId, *hit->faceId);
        surface.insert(surface.end(), more.begin(), more.end());
        return surface;
    }
    if (hit) {   // what is under the pointer joins the selection unless it is part of it
        const doc::SelRef ref = doc::wholeEntityIfSole(*document_, hit->toSelRef(false));
        const auto& items = selection_->items();
        const bool selected = std::any_of(items.begin(), items.end(), [&](const doc::SelRef& s) { return s == ref || (s.entityId == ref.entityId && s.brushId.empty() && ref.instancePath.empty() && s.instancePath.empty()); });
        if (!selected) selectHit(*hit);
    }
    std::vector<std::string> groups;
    std::vector<tools::MenuEntry> entries;
    if (entityDefs_) {
        std::vector<std::string> names;
        for (const core::EntClass& c : entityDefs_->classes) {
            names.push_back(c.name);
            if (c.kind == core::EntClass::Kind::Group) groups.push_back(c.name);
        }
        const auto describe = [this](const std::string& name) -> std::string {
            const core::EntClass* c = entityDefs_ ? entityDefs_->find(name) : nullptr;
            return c ? c->description : std::string();
        };
        const tools::MenuEntry add = tools::addEntityMenu(names, recentAddClasses_, describe);
        if (!add.sub.empty()) {   // no entity definitions loaded: no "Add entity"
            tools::MenuEntry separator;
            separator.separator = true;
            entries.push_back(add);
            entries.push_back(separator);
        }
    }
    auto rest = tools::objectContextMenu(groups, hide_.keys.size());
    entries.insert(entries.end(), rest.begin(), rest.end());
    if (hit && hit->faceId && !hit->brushId.empty() && hit->instance.empty() && !hit->pointEntity) {   // the face under the pointer
        tools::MenuEntry separator;
        separator.separator = true;
        entries.push_back(separator);
        const std::vector<tools::MenuEntry> more = tools::coplanarContextMenu(hit->entityId, hit->brushId, *hit->faceId);
        entries.insert(entries.end(), more.begin(), more.end());
    }
    return entries;
}

std::unique_ptr<QMenu> MainWindow::contextMenuOf(const std::vector<tools::MenuEntry>& entries, render::ViewportWindow* vp) {
    auto menu = std::make_unique<QMenu>();
    menu->setObjectName(QStringLiteral("contextMenu"));
    menu->setToolTipsVisible(true);
    UiEnv ui{this, vp};
    const actions::ActionEnv env{&ui};
    std::function<void(QMenu*, const std::vector<tools::MenuEntry>&)> fill = [&](QMenu* into, const std::vector<tools::MenuEntry>& list) {
        for (const tools::MenuEntry& e : list) {
            if (e.separator) {
                into->addSeparator();
            } else if (!e.sub.empty()) {
                QMenu* sub = into->addMenu(qs(e.label));
                fill(sub, e.sub);
            } else {
                QAction* a = into->addAction(qs(e.label));
                const actions::ActionDef* def = registry_.find(e.action);
                a->setObjectName(qs(e.action));
                a->setToolTip(qs(e.tooltip));
                a->setStatusTip(qs(e.tooltip));
                a->setEnabled(def && registry_.isEnabled(*def, env, e.params));
                const std::string action = e.action;
                const nlohmann::json params = e.params;
                QObject::connect(a, &QAction::triggered, this, [this, vp = QPointer<render::ViewportWindow>(vp), action, params] {
                    UiEnv run{this, vp ? vp.data() : activeViewport()};
                    actions::ActionEnv e2{&run};
                    registry_.run(action, e2, params);
                });
            }
        }
    };
    fill(menu.get(), entries);
    return menu;
}

bool MainWindow::liftMaterialAt(render::ViewportWindow* vp, QPointF p) {
    if (!vp || !document_ || !picker_ || meshMode() || transforming() || knifing() || clipperActive() || box_) return false;
    const QSizeF size = vp->size();
    if (size.width() < 1 || size.height() < 1) return false;
    const render::Ray ray = render::rayThrough(vp->currentView().viewProj, p.x() / size.width() * 2.0 - 1.0, p.y() / size.height() * 2.0 - 1.0);
    const std::optional<render::PickHit> hit = picker_->pick(ray, pickOptions());
    if (!hit || hit->brushId.empty() || !hit->faceId) {
        statusBar()->showMessage(QStringLiteral("Lift material: no face under the cursor"), 4000);
        return false;
    }
    const auto texture = tools::tex::liftMaterial(*document_, {hit->entityId, hit->brushId, *hit->faceId});
    if (!texture || texture->empty()) return false;
    setActiveTexture(*texture);
    statusBar()->showMessage(QString::fromStdString("Lifted " + *texture + "; click a face and a texture tile (or Apply) to use it"), 6000);
    return true;
}

void MainWindow::openContextMenu(render::ViewportWindow* vp, QPointF p) {
    if (!vp) return;
    // after the event that ended the right button has been handled (the menu takes the mouse; the router must not be in the middle of a hold)
    QTimer::singleShot(0, this, [this, vp = QPointer<render::ViewportWindow>(vp), p] {
        if (!vp) return;
        std::unique_ptr<QMenu> menu = buildContextMenu(vp, p);
        if (!menu) return;
        {   // an entity under the cursor: put it in the graph (Unreal: right-click an actor, Add Event / Reference in the Level Blueprint)
            graph::EntityInfo info;
            if (graphPanel_ && graphPanel_->pickEntity && graphPanel_->pickEntity(info) && !info.levelId.isEmpty()) {
                menu->addSeparator();
                QObject::connect(menu->addAction(QStringLiteral("Add to Graph")), &QAction::triggered, this, [this] { addSelectionToGraph(); });
            }
        }
        QMenu* raw = menu.release();
        raw->setAttribute(Qt::WA_DeleteOnClose);
        raw->popup(vp->mapToGlobal(p.toPoint()));
    });
}

bool MainWindow::turnIntoPrefab(const std::string& typedName) {
    namespace fs = std::filesystem;
    if (!document_ || selection_->empty()) return false;
    if (assetsRoot_.empty()) {
        statusBar()->showMessage(QStringLiteral("Turn into prefab: choose the game folder first"), 5000);
        return false;
    }
    const auto extract = tools::extractPrefab(*document_, selection_->items());
    if (!extract) {
        statusBar()->showMessage(QStringLiteral("Turn into prefab: nothing selected can go into a prefab"), 5000);
        return false;
    }
    std::string name = typedName;
    if (name.empty()) {
        const QString title = QStringLiteral("Turn into prefab"), label = QStringLiteral("Name of the prefab (a folder may come first, e.g. props/crate):");
        std::optional<std::string> answer;
        if (nameHandler_) {
            answer = nameHandler_(title, label, QString());
        } else {
            bool ok = false;
            const QString text = QInputDialog::getText(this, title, label, QLineEdit::Normal, QString(), &ok);
            if (ok) answer = text.toStdString();
        }
        if (!answer || answer->empty()) return false;
        name = *answer;
    }
    std::string problem;
    const std::string file = tools::prefabFileName(prefabRoot_, name, problem);
    if (file.empty()) {
        statusBar()->showMessage(qs(problem), 6000);
        return false;
    }
    const fs::path target = fs::path(assetsRoot_) / file;
    std::error_code ec;
    if (fs::exists(target, ec) && !confirm(QStringLiteral("Turn into prefab"), qs("\"" + file + "\" exists already. Replace it? (Instances of it in other maps change too.)"))) return false;

    const tools::EditResult swap = tools::replaceWithInstance(document_, selection_->items(), file, extract->pivot);
    if (!swap.ok()) {
        if (!swap.error.empty()) statusBar()->showMessage(qs(swap.error), 6000);
        return false;
    }
    const doc::LoadResult prefab = doc::loadDocumentText(extract->file.dump());
    if (!prefab.version) {
        reportError(qs("Turn into prefab: " + prefab.error));
        return false;
    }
    const std::string written = doc::saveDocumentFile(*prefab.version, target);
    if (!written.empty()) {
        reportError(qs("Turn into prefab: " + written));
        return false;
    }
    prefabLib_->refresh();
    emit prefabFileWritten();
    return applyEdit(swap);
}

// ---- the clipboard -------------------------------------------------------------------------------------------------------------------

bool MainWindow::copySelected() {
    if (!document_) return false;
    const auto payload = tools::buildClipboard(*document_, selection_->items());
    if (!payload) {
        statusBar()->showMessage(QStringLiteral("Copy: nothing selected"), 4000);
        return false;
    }
    if (QClipboard* cb = QGuiApplication::clipboard()) cb->setText(qs(tools::serializeClipboard(*payload)));
    statusBar()->showMessage(QStringLiteral("Copied %1 item%2").arg(payload->size()).arg(payload->size() > 1 ? "s" : ""), 4000);
    return true;
}

bool MainWindow::cutSelected() {
    if (!document_ || !copySelected()) return false;
    return deleteSelected();
}

bool MainWindow::pasteClipboard(const core::Vec3& offset) {
    if (!document_) return false;
    const QClipboard* cb = QGuiApplication::clipboard();
    const auto payload = cb ? tools::parseClipboard(cb->text().toStdString()) : std::nullopt;
    if (!payload) {
        statusBar()->showMessage(QStringLiteral("Paste: the clipboard holds no copied editor items"), 4000);
        return false;
    }
    return applyEdit(tools::pasteInto(document_, *payload, offset));
}

bool MainWindow::setLevelKeys(const std::string& label, const std::vector<std::pair<std::string, std::optional<std::string>>>& changes) {
    if (!document_) return false;
    const auto after = doc::setLevelKeys(document_, changes);
    return after && commitEdit(label, after);
}

// ---- hiding --------------------------------------------------------------------------------------------------------------------------

void MainWindow::setSelectFilter(tools::SelectFilter filter) {
    if (selectFilter_ == filter) return;
    selectFilter_ = filter;
    statusBar()->showMessage(filter == tools::SelectFilter::All        ? QStringLiteral("Selection filter off")
                             : filter == tools::SelectFilter::Brushes  ? QStringLiteral("Selection filter: only brushes")
                             : filter == tools::SelectFilter::Entities ? QStringLiteral("Selection filter: only entities")
                                                                       : QStringLiteral("Selection filter: only faces"),
                             5000);
    emit toolLineChanged();
}

render::PickOptions MainWindow::selectOptions() const {
    render::PickOptions o = pickOptions();
    if (selectFilter_ == tools::SelectFilter::All || !picker_ || !picker_->snapshot()) return o;
    filterSet_ = tools::filteredOut(*picker_->snapshot(), selectFilter_);
    if (hiddenSet_) filterSet_.insert(hiddenSet_->begin(), hiddenSet_->end());
    o.hidden = &filterSet_;
    return o;
}

render::PickOptions MainWindow::pickOptions() const {
    render::PickOptions o;
    o.hidden = hiddenSet_.get();
    return o;
}

void MainWindow::refreshHidden() {
    std::shared_ptr<const std::unordered_set<scene::ObjectKey, scene::ObjectKey::Hash>> next;
    if (hide_.any() && picker_ && picker_->snapshot()) {
        auto set = tools::hiddenObjects(*picker_->snapshot(), hide_);
        if (!set.empty()) next = std::make_shared<const std::unordered_set<scene::ObjectKey, scene::ObjectKey::Hash>>(std::move(set));
    }
    const bool changed = (next != nullptr) != (hiddenSet_ != nullptr) || (next && hiddenSet_ && *next != *hiddenSet_);
    hiddenSet_ = std::move(next);
    if (changed && services_.renderThread) services_.renderThread->setHiddenObjects(hiddenSet_);
    if (changed) refreshModels();
    // a hidden thing cannot stay selected: it could still be moved or deleted unseen
    if (document_ && !selection_->empty()) {
        const std::vector<doc::SelRef> keep = tools::pruneHidden(*document_, selection_->items(), hide_);
        if (keep.size() != selection_->items().size()) {
            if (keep.empty()) selection_->clear();
            else selection_->selectMany(*document_, keep);
        }
    }
    if (changed) refreshOutline();
}

bool MainWindow::hideSelected() {
    if (!document_) return false;
    const std::vector<std::string> keys = tools::hideKeys(selection_->items());
    if (keys.empty()) return false;
    std::set<std::string> all = hide_.keys;
    all.insert(keys.begin(), keys.end());
    setHiddenKeys(all);
    statusBar()->showMessage(QStringLiteral("Hidden: %1. Unhide all shows everything again.").arg(keys.size()), 5000);
    return true;
}

bool MainWindow::selectionBack() { return stepSelection(false); }
bool MainWindow::selectionForward() { return stepSelection(true); }

bool MainWindow::stepSelection(bool forward) {
    if (!document_) return false;
    // a step whose things are gone (or hidden) may resolve to what is selected already: go on to the next
    while (const auto state = forward ? selectionHistory_.forward() : selectionHistory_.back()) {
        std::vector<doc::SelRef> refs;
        for (const doc::SelRef& r : *state)
            if (const auto now = doc::followInto(*document_, r)) refs.push_back(*now);
        refs = tools::pruneHidden(*document_, refs, hide_);
        if (refs == selection_->items() || (refs.empty() && !state->empty())) continue;
        steppingSelection_ = true;
        selection_->selectMany(*document_, refs);
        steppingSelection_ = false;
        return true;
    }
    statusBar()->showMessage(forward ? QStringLiteral("No later selection") : QStringLiteral("No earlier selection"), 3000);
    return false;
}

bool MainWindow::hideUnselected() {
    if (!document_) return false;
    const std::vector<std::string> keys = tools::unselectedKeys(*document_, selection_->items());
    if (keys.empty()) return false;
    std::set<std::string> all = hide_.keys;
    all.insert(keys.begin(), keys.end());
    setHiddenKeys(all);
    statusBar()->showMessage(QStringLiteral("Only the selection is shown. Unhide all shows everything again."), 5000);
    return true;
}

void MainWindow::unhideAll() { setHiddenKeys({}); }

HideDialog* MainWindow::openHideDialog(bool show) {
    if (!hideDialog_) hideDialog_ = new HideDialog(*this);
    hideDialog_->refresh();
    if (show) {
        hideDialog_->show();
        hideDialog_->raise();
        hideDialog_->activateWindow();
    }
    return hideDialog_;
}

void MainWindow::setUvLock(bool on) {
    if (uvLock_ == on) return;
    uvLock_ = on;
    if (services_.settings) services_.settings->setValue("edit/uvLock", on);
    statusBar()->showMessage(on ? QStringLiteral("UV lock on: textures stay on the faces when you move, rotate or scale")
                                : QStringLiteral("UV lock off: textures stay where they are in space and slide over the faces"),
                             4000);
    emit editorPrefsChanged();
}

void MainWindow::setHiddenKeys(const std::set<std::string>& keys) {
    if (hide_.keys == keys) return;
    hide_.keys = keys;
    refreshHidden();
    refreshOverlays();
    emit hiddenChanged();
}

void MainWindow::setHideRules(const std::vector<tools::HideRule>& rules) {
    if (hide_.rules == rules) return;
    const bool listChanged = tools::rulePatterns(rules) != tools::rulePatterns(hide_.rules);
    applyHideRules(rules);
    if (listChanged) writeHideGroups();
}

void MainWindow::syncHideGroups() {
    if (assetsRoot_.empty()) return;
    std::optional<std::vector<std::string>> groups;
    try {
        groups = core::loadProfile(std::filesystem::path(assetsRoot_)).hideGroups;
    } catch (const std::exception&) {
        return;   // a broken game_profile.json is reported where the profile is loaded
    }
    if (groups) applyHideRules(tools::rulesFromGroups(*groups, hide_.rules));
    else if (std::any_of(hide_.rules.begin(), hide_.rules.end(), [](const tools::HideRule& r) { return r.custom; })) writeHideGroups();
}

void MainWindow::writeHideGroups() {
    if (assetsRoot_.empty()) return;
    const std::filesystem::path root(assetsRoot_);
    const std::vector<std::string> patterns = tools::rulePatterns(hide_.rules);
    std::string error;
    try {
        if (core::loadProfile(root).hideGroups == patterns) return;
        error = core::writeProfileFile(root, {{"hideGroups", patterns}});
    } catch (const std::exception& e) {
        error = e.what();   // a broken file is left as it is
    }
    if (!error.empty()) reportError(QStringLiteral("Hide groups not saved to game_profile.json: ") + QString::fromStdString(error));
}

void MainWindow::applyHideRules(const std::vector<tools::HideRule>& rules) {
    if (hide_.rules == rules) return;
    hide_.rules = rules;
    if (services_.settings)
        services_.settings->setValue("view/hideRules", qs(tools::hideRulesToJson(rules).dump()));
    refreshHidden();
    refreshOverlays();
    emit hiddenChanged();
}

void MainWindow::saveLayoutPresetWithDialog() {
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("Save layout preset"), QStringLiteral("Name"), QLineEdit::Normal, QString(), &ok).trimmed();
    if (ok && !name.isEmpty()) saveLayoutPreset(name.toStdString());
}

} // namespace native::ui
