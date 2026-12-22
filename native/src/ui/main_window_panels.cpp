// ui/main_window_panels -- the Place, Outliner and Details docks of the main window and what they ask of it (T4.4): the docks themselves, hide toggles and
// selection from the Outliner, Details edits (tools/details), and placing entities and prefabs where the camera looks.
#include <DockAreaWidget.h>
#include <DockManager.h>
#include <DockWidget.h>

#include <QFileInfo>
#include <QResizeEvent>
#include <QSettings>
#include <QStatusBar>

#include <cmath>
#include <filesystem>
#include <QFileDialog>
#include <QImage>

#include "core/entdef.h"
#include "doc/selection.h"
#include "render/picking.h"
#include "render/viewport_window.h"
#include "scene/point_box.h"
#include "tools/entity_edit.h"
#include "ui/details_panel.h"
#include "ui/graph_window.h"
#include "ui/main_window.h"
#include "ui/view_helpers.h"
#include "ui/outliner_panel.h"
#include "ui/groups_panel.h"
#include "ui/history_panel.h"
#include "graph/graph_panel.h"
#include "ui/messages_panel.h"
#include "ui/adjust_panel.h"
#include "ui/lighting_panel.h"
#include "ui/tool_options_panel.h"
#include "ui/mesh_panel.h"
#include "ui/level_settings_panel.h"
#include "ui/place_panel.h"
#include "ui/surface_panel.h"
#include "render/render_thread.h"
#include "ui/texture_browser_panel.h"

namespace native::ui {

namespace {
constexpr int kLeftWidth = 250;
constexpr int kRightWidth = 380;

// The dock title (which ADS also shows on the floating window, DX.8c): "Graph", "Graph — <file name without .rgraph.json>" and
// " *" while the open graph has unsaved changes.
void updateGraphTitle(MainWindow& w) {
    ads::CDockWidget* dock = w.graphDock();
    graph::GraphPanel* panel = w.graphPanel();
    if (!dock || !panel) return;
    QString title = QStringLiteral("Graph");
    const QString path = panel->filePath();
    if (!path.isEmpty()) {
        QString name = QFileInfo(path).fileName();
        if (name.endsWith(QStringLiteral(".rgraph.json"))) name.chop(12);
        title += QStringLiteral(" — ") + name;
    }
    if (panel->dirty()) title += QStringLiteral(" *");
    dock->setWindowTitle(title);
}

// Records the size of the floating graph window while it is resized (DX.8c): the last size goes into "graph/windowSize" when the
// window is docked or closed again. It lives as long as the floating window it watches.
class GraphWinSizeRecorder : public QObject {
public:
    GraphWinSizeRecorder(std::function<void(const QSize&)> fn, QObject* parent) : QObject(parent), fn_(std::move(fn)) {}
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Resize) fn_(static_cast<QResizeEvent*>(e)->size());
        return false;
    }

private:
    std::function<void(const QSize&)> fn_;
};
} // namespace

// The floating graph window behaves like an application window (DX.8c): a minimize button and (on Windows) a taskbar entry, and
// its size is recorded for "graph/windowSize". Does nothing while the dock is not floating; safe to call again.
void MainWindow::makeGraphWindowStandalone() {
    auto* box = graphDock_ ? graphDock_->floatingDockContainer() : nullptr;
    if (!box) return;
    if (!box->windowFlags().testFlag(Qt::WindowMinimizeButtonHint)) makeStandaloneWindow(box);
    if (graphWinWatch_ != box) {   // record its size while it is up (once per window)
        graphWinWatch_ = box;
        box->installEventFilter(new GraphWinSizeRecorder([this](const QSize& size) { graphWinSize_ = size; }, box));
    }
}

// The graph dock as a window of the size it last had. The size is read before it floats: the window starts at the size of the tab it
// came from, and the size recorder would take that for the user's choice.
void MainWindow::floatGraphWindow() {
    const QSize wanted = settings() ? settings()->value(QStringLiteral("graph/windowSize"), graphWinSize_).toSize() : graphWinSize_;
    graphDock_->setFloating();
    makeGraphWindowStandalone();
    if (auto* box = graphDock_->floatingDockContainer()) box->resize(wanted);
}

void MainWindow::createToolDocks() {
    const auto make = [this](const char* title, const char* objectName, QWidget* w) {
        auto* dock = new ads::CDockWidget(dockManager_, QString::fromLatin1(title));
        dock->setObjectName(QString::fromLatin1(objectName));
        dock->setWidget(w, ads::CDockWidget::ForceNoScrollArea);
        return dock;
    };
    outliner_ = new OutlinerPanel(*this);
    outlinerDock_ = make("Outliner", "outlinerDock", outliner_);
    details_ = new DetailsPanel(*this);
    detailsDock_ = make("Details", "detailsDock", details_);
    surface_ = new SurfacePanel(*this);
    surfaceDock_ = make("Surface", "surfaceDock", surface_);
    textureBrowser_ = new TextureBrowserPanel(*this);
    texturesDock_ = make("Textures", "texturesDock", textureBrowser_);
    groupsPanel_ = new GroupsPanel(*this);
    groupsDock_ = make("Groups", "groupsDock", groupsPanel_);
    levelPanel_ = new LevelSettingsPanel(*this);
    levelDock_ = make("Level", "levelDock", levelPanel_);
    historyPanel_ = new HistoryPanel(*this);
    historyDock_ = make("History", "historyDock", historyPanel_);
    messagesPanel_ = new MessagesPanel(*this);
    messagesDock_ = make("Messages", "messagesDock", messagesPanel_);
    graphPanel_ = new graph::GraphPanel();
    const auto describe = [](const core::Entity& e) {
        graph::EntityInfo info;
        info.levelId = QString::fromStdString(e.id);
        info.levelClass = QString::fromStdString(e.classname);
        const auto it = e.keyvalues.find("targetname");
        if (it != e.keyvalues.end()) info.name = QString::fromStdString(it->second);
        return info;
    };
    graphPanel_->pickEntity = [this, describe](graph::EntityInfo& info) {   // the selected entity: id, class and name
        const doc::SelRef* p = document_ && selection_ ? selection_->primary() : nullptr;
        if (!p || !p->instancePath.empty() || p->entityId.empty()) return false;
        const int i = document_->findEntity(p->entityId);
        if (i < 0) return false;
        info = describe(document_->entities[static_cast<size_t>(i)]->typed);
        return true;
    };
    graphPanel_->findEntity = [this, describe](const QString& levelId, graph::EntityInfo& info) {   // a typed level id
        if (!document_ || levelId.isEmpty()) return false;
        const int i = document_->findEntity(levelId.toStdString());
        if (i < 0) return false;
        info = describe(document_->entities[static_cast<size_t>(i)]->typed);
        return true;
    };
    graphPanel_->placeInLevel = [this](const std::vector<std::pair<std::string, std::string>>& kv) {
        QString err;
        if (!graphPanel_->publishScript(QString::fromStdString(assetsRoot_), &err) && !err.isEmpty()) statusBar()->showMessage(err, 6000);
        return placeEntity("logic_graph", kv);
    };
    graphPanel_->gameRoot = [this] { return QString::fromStdString(assetsRoot_); };
    graphPanel_->gameExe = [this] { return QString::fromStdString(launchSettings().exe); };
    graphPanel_->saveMap = [this] { saveDocument(); };
    graphPanel_->gameWorkingDir = [this] { return QString::fromStdString(launchSettings().workingDir); };
    const auto apiKey = [this] {   // per assets folder, like the game settings
        QString k = QString::fromStdString(assetsRoot_);
        for (QChar& c : k) if (c == QLatin1Char('/') || c == QLatin1Char('\\') || c == QLatin1Char(':')) c = QLatin1Char('|');
        return QStringLiteral("graph/apiFile/") + k;
    };
    graphPanel_->apiFileSetting = [this, apiKey] { return settings() ? settings()->value(apiKey()).toString() : QString(); };
    graphPanel_->rememberApiFile = [this, apiKey](const QString& p) { if (settings()) settings()->setValue(apiKey(), p); };
    graphPanel_->snapSetting = [this] { return settings() ? settings()->value(QStringLiteral("graph/snap"), true).toBool() : true; };
    graphPanel_->rememberSnap = [this](bool on) { if (settings()) settings()->setValue(QStringLiteral("graph/snap"), on); };
    graphPanel_->setSnapEnabled(graphPanel_->snapSetting());
    graphPanel_->levelName = [this] {   // maps/e1m1.map.json -> e1m1 (the game names the level after its file)
        if (!document_ || document_->path.empty()) return QString();
        QString base = QFileInfo(QString::fromStdString(document_->path)).fileName();
        return base.section(QLatin1Char('.'), 0, 0);
    };
    QObject::connect(this, &MainWindow::documentChanged, graphPanel_, [this] { graphPanel_->levelChanged(); });
    QObject::connect(this, &MainWindow::documentEdited, graphPanel_, [this] { graphPanel_->syncEntities(); });   // entities renamed or deleted in the level
    graphPanel_->refreshApi();   // GameData/script_api.json, when the game has written it
    QObject::connect(this, &MainWindow::selectionChanged, graphPanel_, [this] { graphPanel_->levelSelectionChanged(); });   // the palette's entity section
    graphDock_ = make("Graph", "graphDock", graphPanel_);
    // The graph editor is its own window (DX.8c): shown and not floating, it floats unless the user docked it ("graph/docked");
    // the floating window opens with the size it was last given ("graph/windowSize") and gets a minimize button and a taskbar entry.
    graphPanel_->isDocked = [this] { return graphDocked(); };
    graphPanel_->setDocked = [this](bool docked) { setGraphDocked(docked); };
    graphPanel_->canAssign = [this] {   // exactly one logic_graph entity selected: the button becomes "Assign to selected"
        const doc::SelRef* p = document_ && selection_ ? selection_->primary() : nullptr;
        if (!p || !p->instancePath.empty() || p->entityId.empty()) return false;
        const int i = document_->findEntity(p->entityId);
        if (i < 0) return false;
        return document_->entities[static_cast<size_t>(i)]->typed.classname == "logic_graph";
    };
    graphPanel_->assignToSelected = [this](const std::string& graphPath) {   // one undo step "Assign graph"
        const doc::SelRef* p = document_ && selection_ ? selection_->primary() : nullptr;
        if (!p || p->entityId.empty()) return false;
        const std::string entityId = p->entityId;   // applyEdit changes the selection: the pointer must not be used afterwards
        QString err;   // the game runs the script compiled beside the graph, as Place in level does
        if (!graphPanel_->publishScript(QString::fromStdString(assetsRoot_), &err) && !err.isEmpty()) statusBar()->showMessage(err, 6000);
        tools::EditResult r = tools::setKeyvalue(document(), entityId, "graph", graphPath);
        r.label = "Assign graph";
        if (!applyEdit(r)) return false;
        statusBar()->showMessage(QString::fromStdString("Assigned " + graphPath + " to " + entityId), 5000);
        return true;
    };
    QObject::connect(graphPanel_, &graph::GraphPanel::changed, graphDock_, [this] { updateGraphTitle(*this); });
    QObject::connect(graphDock_, &ads::CDockWidget::visibilityChanged, graphDock_, [this](bool open) {
        if (!open) {   // closed from its window: remember the size (a closed tab has none, and must not replace the saved one)
            if (settings() && graphDock_->isFloating()) settings()->setValue(QStringLiteral("graph/windowSize"), graphWinSize_);
            return;
        }
        makeGraphWindowStandalone();   // the floating window is an application window whenever it is shown (DX.8c)
        if (graphDock_->isFloating() || graphDocked()) return;
        floatGraphWindow();
    });
    QObject::connect(graphDock_, &ads::CDockWidget::topLevelChanged, graphDock_, [this](bool floating) {
        if (floating) {
            if (settings()) graphWinSize_ = settings()->value(QStringLiteral("graph/windowSize"), graphWinSize_).toSize();
            makeGraphWindowStandalone();
        } else if (settings()) {
            settings()->setValue(QStringLiteral("graph/windowSize"), graphWinSize_);
        }
        if (settings()) settings()->setValue(QStringLiteral("graph/docked"), !floating);
        if (graphPanel_) graphPanel_->dockStateChanged();
    });
    graphPanel_->dockStateChanged();
    adjustPanel_ = new AdjustPanel(*this);
    adjustDock_ = make("Adjust", "adjustDock", adjustPanel_);
    lightingPanel_ = new LightingPanel(*this);
    lightingDock_ = make("Lighting", "lightingDock", lightingPanel_);
    toolOptionsPanel_ = new ToolOptionsPanel(*this);
    toolOptionsDock_ = make("Tool", "toolOptionsDock", toolOptionsPanel_);
    meshPanel_ = new MeshPanel(*this);
    meshDock_ = make("Mesh", "meshDock", meshPanel_);
    place_ = new PlacePanel(*this);
    placeDock_ = make("Place", "placeDock", place_);
}

// Place on the left; on the right the Outliner above the Details, which share their area with Stats as tabs.
void MainWindow::layoutToolDocks(ads::CDockAreaWidget* statsArea) {
    detailsDock_->setAsCurrentTab();
    ads::CDockAreaWidget* detailsArea = dockManager_->addDockWidget(ads::CenterDockWidgetArea, detailsDock_, statsArea);
    dockManager_->addDockWidget(ads::CenterDockWidgetArea, surfaceDock_, detailsArea);
    dockManager_->addDockWidget(ads::CenterDockWidgetArea, levelDock_, detailsArea);
    dockManager_->addDockWidget(ads::CenterDockWidgetArea, historyDock_, detailsArea);
    dockManager_->addDockWidget(ads::CenterDockWidgetArea, messagesDock_, detailsArea);
    dockManager_->addDockWidget(ads::CenterDockWidgetArea, graphDock_, detailsArea);
    dockManager_->addDockWidget(ads::CenterDockWidgetArea, adjustDock_, detailsArea);
    dockManager_->addDockWidget(ads::CenterDockWidgetArea, lightingDock_, detailsArea);
    dockManager_->addDockWidget(ads::CenterDockWidgetArea, toolOptionsDock_, detailsArea);
    dockManager_->addDockWidget(ads::CenterDockWidgetArea, meshDock_, detailsArea);
    detailsDock_->setAsCurrentTab();
    ads::CDockAreaWidget* outlinerArea = dockManager_->addDockWidget(ads::TopDockWidgetArea, outlinerDock_, detailsArea);
    dockManager_->setSplitterSizes(outlinerArea, {360, 440});
    (void)kRightWidth;
}

// The graph editor as its own window (DX.8c): docked means it sits in the Details area like the other tool docks; not docked
// (the default) it floats as a window with a minimize button. The choice is kept in "graph/docked".
bool MainWindow::graphDocked() const {
    return settings() && settings()->value(QStringLiteral("graph/docked"), false).toBool();
}

void MainWindow::setGraphDocked(bool docked) {
    if (settings()) settings()->setValue(QStringLiteral("graph/docked"), docked);
    if (!graphDock_) return;
    if (docked) {
        if (graphDock_->isFloating())
            dockManager_->addDockWidget(ads::CenterDockWidgetArea, graphDock_, detailsDock_ ? detailsDock_->dockAreaWidget() : nullptr);
    } else if (!graphDock_->isFloating()) {
        floatGraphWindow();
    }
    if (graphPanel_) graphPanel_->dockStateChanged();
}

// ---- what the panels ask for -------------------------------------------------------------------------------------------------------

void MainWindow::toggleHiddenKey(const std::string& key) {
    std::set<std::string> keys = hide_.keys;
    if (!keys.erase(key)) keys.insert(key);
    setHiddenKeys(keys);
}

bool MainWindow::selectFromOutliner(const doc::SelRef& ref, bool hidden, bool toggle) {
    if (!document_) return false;
    if (hidden) {   // a hidden thing cannot be selected (it could be moved or deleted unseen): the click only says how to get it back
        statusBar()->showMessage(QString::fromLatin1(tools::hiddenRowMessage()), 5000);
        return false;
    }
    if (toggle) selection_->toggle(*document_, ref);
    else selection_->select(ref);
    return true;
}

bool MainWindow::editDetails(const tools::DetailsEdit& edit, const tools::EditValue& value) {
    if (!document_) return false;
    return applyEdit(tools::applyDetailsEdit(document_, entityDefs_.get(), edit, value), false);
}

render::Vec3 MainWindow::placementPoint(const std::string& classname, const render::Ray* through, render::Vec3* surfaceNormal, double step) const {
    render::Vec3 point{0, 0, 0}, normal{0, 1, 0};
    std::optional<render::Ray> ray;
    if (through) {   // a drop: the ray through the pointer
        ray = *through;
        point = through->origin + through->dir * 10.0;
    } else if (render::ViewportWindow* vp = activeViewport()) {   // a click on the list: where the camera looks
        const render::Camera& cam = vp->rig().active();
        const render::Vec3 eye = cam.eye(), target = cam.target();
        const render::Vec3 delta = target - eye;
        const double len = render::length(delta);
        point = target;
        if (len > 1e-9) ray = render::Ray{eye, delta * (1.0 / len)};
    }
    if (ray) {
        std::optional<render::PickHit> hit;
        if (picker_) hit = picker_->pick(*ray, pickOptions());
        if (hit) {
            point = hit->point;
            normal = hit->normal;
        } else if (ray->dir.y < -1e-3 && ray->origin.y > 0) {   // the ground at height 0, when it is in front of the camera and not too far
            const double s = -ray->origin.y / ray->dir.y;
            if (s < 200) {
                point = ray->origin + ray->dir * s;
                normal = {0, 1, 0};
            }
        }
    }
    if (surfaceNormal) *surfaceNormal = normal;
    // the entity rests on the surface it lands on (tools::restingOrigin); a prefab is the point itself
    const scene::Box box = classname.empty() ? scene::Box{} : scene::classBoxes(entityDefs_.get())(classname);
    const core::Vec3 o = tools::restingOrigin({point.x, point.y, point.z}, {normal.x, normal.y, normal.z}, {box.min[0], box.min[1], box.min[2]},
                                              {box.max[0], box.max[1], box.max[2]}, step);
    return {o.x, o.y, o.z};
}

double MainWindow::placementStep(const render::ViewportWindow* vp) const { return vp ? render::snapStep(vp->rig().settings()) : 0.0; }

bool MainWindow::placeEntity(const std::string& classname, const std::vector<std::pair<std::string, std::string>>& keyvalues) {
    if (!document_ || classname.empty()) return false;
    const render::Vec3 o = placementPoint(classname, nullptr, nullptr, placementStep(activeViewport()));
    return applyEdit(tools::addPointEntity(document_, classname, {o.x, o.y, o.z}, keyvalues));
}

render::ViewportWindow* MainWindow::viewportAtGlobal(QPoint global, QPointF* local) const {
    for (const ViewportPanel& panel : panels_) {
        if (!panel.window || !panel.container || !panel.container->isVisible()) continue;
        const QPoint p = panel.container->mapFromGlobal(global);
        if (!panel.container->rect().contains(p)) continue;
        if (local) *local = QPointF(p);
        return panel.window;
    }
    return nullptr;
}

bool MainWindow::dropPlaceable(QPoint global, const PlaceDrop& what) {
    QPointF p;
    render::ViewportWindow* vp = viewportAtGlobal(global, &p);
    if (!vp || !document_) return false;
    const render::Ray ray = rayAt(vp->currentView(), vp->size(), p);
    if (what.prefab) {
        const render::Vec3 o = placementPoint("", &ray, nullptr, placementStep(vp));
        return applyEdit(tools::spawnInstance(document_, what.id, {o.x, o.y, o.z}));
    }
    const render::Vec3 o = placementPoint(what.id, &ray, nullptr, placementStep(vp));
    return applyEdit(tools::addPointEntity(document_, what.id, {o.x, o.y, o.z}, what.keyvalues));
}

// ---- the ghost of a drag from Place (PG.12) -----------------------------------------------------------------------------------

size_t MainWindow::placeGhostLines() const { return placeGhost_.lines.size(); }

bool MainWindow::showPlaceGhost(const PlaceDrop& what, const render::Vec3& at) {
    std::vector<core::Entity> entities;
    if (what.prefab) {
        if (prefabLib_)
            if (const auto file = prefabLib_->get(what.id); file->doc) entities = file->doc->entities;
    } else {
        core::Entity e;
        e.id = "ghost";
        e.classname = what.id;
        for (const auto& [k, v] : what.keyvalues) e.keyvalues[k] = v;
        entities.push_back(std::move(e));
    }
    placeGhost_ = placementGhost(entities, {at.x, at.y, at.z}, scene::classBoxes(entityDefinitions()));
    refreshOverlays();
    return !placeGhost_.lines.empty();
}

void MainWindow::dragPlaceable(QPoint global, const PlaceDrop& what) {
    QPointF p;
    render::ViewportWindow* vp = viewportAtGlobal(global, &p);
    if (!vp || !document_) {
        endDragPlaceable();
        return;
    }
    const render::Ray ray = rayAt(vp->currentView(), vp->size(), p);
    showPlaceGhost(what, placementPoint(what.prefab ? std::string() : what.id, &ray, nullptr, placementStep(vp)));
}

void MainWindow::endDragPlaceable() {
    if (placeGhost_.lines.empty() && placeGhost_.fills.empty()) return;
    placeGhost_ = {};
    refreshOverlays();
}

bool MainWindow::placePrefab(const std::string& file) {
    if (!document_ || file.empty()) return false;
    const render::Vec3 o = placementPoint("", nullptr, nullptr, placementStep(activeViewport()));
    return applyEdit(tools::spawnInstance(document_, file, {o.x, o.y, o.z}));
}

} // namespace native::ui

namespace native::ui {
void MainWindow::addSelectionToGraph() {
    if (!graphPanel_ || !graphDock_) return;
    graphDock_->toggleView(true);
    graphDock_->setAsCurrentTab();
    graphPanel_->referenceSelected();
}

bool MainWindow::openGraph(const std::string& rel) {
    if (!graphPanel_ || !graphDock_) return false;
    if (assetsRoot_.empty()) {
        statusBar()->showMessage(QStringLiteral("Open a game folder first"), 5000);
        return false;
    }
    std::error_code ec;
    const std::filesystem::path full = std::filesystem::path(assetsRoot_) / QString::fromStdString(rel).toStdString();
    if (rel.empty() || !std::filesystem::is_regular_file(full, ec)) {
        statusBar()->showMessage(QString::fromStdString(rel + " is not in the game folder " + assetsRoot_), 5000);
        return false;
    }
    if (graphPanel_->dirty()) {
        if (graphPanel_->filePath().isEmpty()) {   // unsaved and without a file: it would be lost
            statusBar()->showMessage(QStringLiteral("Save the open graph first"), 5000);
            return false;
        }
        QString err;
        if (!graphPanel_->saveFile(graphPanel_->filePath(), &err)) {
            if (!err.isEmpty()) statusBar()->showMessage(err, 6000);
            return false;
        }
    }
    graphDock_->toggleView(true);
    // The graph editor is a window by default (DX.8c): not docked, it floats. toggleView does not show a dock that claims to be
    // open inside a not yet shown window (the offscreen tests), so float it here; the visibilityChanged rule covers the rest.
    if (!graphDocked() && !graphDock_->isFloating()) floatGraphWindow();
    makeGraphWindowStandalone();
    QString err;
    if (!graphPanel_->openFile(QString::fromStdString(full.string()), &err)) {
        if (!err.isEmpty()) statusBar()->showMessage(err, 6000);
        return false;
    }
    updateGraphTitle(*this);
    statusBar()->showMessage(QString::fromStdString("Opened " + rel), 5000);
    return true;
}
void MainWindow::rescanTextures() {
    if (services_.renderThread) services_.renderThread->refreshTextures();
    if (textureBrowser_) textureBrowser_->reload();
}

void MainWindow::screenshotWithDialog() {
    const QString folder = lastFolder("screenshot", QString::fromStdString(assetsRoot_));
    const std::filesystem::path map = document_ && !document_->path.empty() ? std::filesystem::path(document_->path) : std::filesystem::path("untitled");
    std::string base = map.filename().string();
    if (const size_t dot = base.find('.'); dot != std::string::npos) base.resize(dot);
    const QString file = QFileDialog::getSaveFileName(this, QStringLiteral("Save screenshot"), folder + QLatin1Char('/') + QString::fromStdString(base) + QStringLiteral(".png"), QStringLiteral("PNG (*.png)"));
    if (file.isEmpty()) return;
    rememberFolder("screenshot", file);
    saveScreenshot(file.toUtf8().toStdString());
}

bool MainWindow::saveScreenshot(const std::string& path) {
    render::ViewportWindow* vp = activeViewport();
    const render::CapturedImage frame = vp ? vp->capture() : render::CapturedImage{};
    if (!frame.ok()) {
        statusBar()->showMessage(QStringLiteral("Screenshot: there is no picture to save"), 5000);
        return false;
    }
    const QImage image(frame.rgba.data(), static_cast<int>(frame.width), static_cast<int>(frame.height), static_cast<qsizetype>(frame.width) * 4, QImage::Format_RGBA8888);
    if (!image.save(QString::fromStdString(path), "PNG")) {
        reportError(QStringLiteral("Screenshot: cannot write %1").arg(QString::fromStdString(path)));
        return false;
    }
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QString::fromStdString(path)), 6000);
    return true;
}

} // namespace native::ui
