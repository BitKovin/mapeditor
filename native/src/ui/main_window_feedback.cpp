// ui/main_window_feedback -- MainWindow: no action is silent (DX.15b) and results show near the eye (DX.5). Every run of an action passes the registry's observer:
// what the user can see (the document, the selection, the tool, the cameras and view settings, the panels, the dialogs, the toasts) is noted before and compared
// after; when nothing changed, the action's message, or why it did nothing, goes into a toast. A key bound to an action that cannot run now says why too.
#include <DockManager.h>
#include <DockWidget.h>

#include <QApplication>
#include <QDialog>
#include <QStatusBar>

#include "doc/selection.h"
#include "graph/graph_info.h"
#include "render/viewport_window.h"
#include "tools/status_text.h"
#include "ui/app_actions.h"
#include "ui/main_window.h"
#include "ui/messages_panel.h"
#include "ui/notifications.h"
#include "ui/status_bar.h"
#include "ui/view_helpers.h"

namespace native::ui {

namespace {

// A dialog that was shown while an action ran counts as its feedback ("opens"), even when it was closed again before the action returned.
class DialogWatch : public QObject {
public:
    using QObject::QObject;
    int shown = 0;

protected:
    bool eventFilter(QObject* watched, QEvent* e) override {
        if (e->type() == QEvent::Show && qobject_cast<QDialog*>(watched)) ++shown;
        return false;
    }
};

QString plainLabel(const actions::ActionDef& def) {
    QString s = QString::fromStdString(def.menuLabel.empty() ? def.label : def.menuLabel);
    s.remove(QLatin1Char('&'));
    s.remove(QStringLiteral("..."));
    s.remove(QChar(0x2026));
    return s.trimmed();
}

} // namespace

// ---- toasts ------------------------------------------------------------------------------------------------------------------------------

void MainWindow::toast(const QString& text, bool error) {
    if (text.isEmpty()) return;
    if (!notifications_) notifications_ = new Notifications(this);
    QRect area(mapToGlobal(QPoint(0, 0)), size());
    for (const ViewportPanel& p : panels_)
        if (p.window == activeViewport() && p.container && p.container->isVisible()) area = QRect(p.container->mapToGlobal(QPoint(0, 0)), p.container->size());
    notifications_->post(text, error, area, isVisible() && !isMinimized());
    if (messagesPanel_) messagesPanel_->add(text);
}

void MainWindow::toastChoice(const QString& text, const QStringList& buttons, std::function<void(int)> chosen) {
    if (!notifications_) notifications_ = new Notifications(this);
    const QRect area(mapToGlobal(QPoint(0, 0)), size());
    notifications_->postChoice(text, buttons, std::move(chosen), area, isVisible() && !isMinimized());
    if (messagesPanel_) messagesPanel_->add(text);
}

bool MainWindow::chooseToast(const QString& button) { return notifications_ && notifications_->choose(button); }

QStringList MainWindow::toasts() const { return notifications_ ? notifications_->texts() : QStringList(); }

int MainWindow::toastsPosted() const { return notifications_ ? notifications_->posted() : 0; }

// ---- why an action cannot run -------------------------------------------------------------------------------------------------------------

std::string MainWindow::whyNot(const actions::ActionDef& def, const actions::ActionEnv& env, const nlohmann::json& params) const {
    if (def.whyDisabled)
        if (std::string why = def.whyDisabled(env, params); !why.empty()) return why;
    if (def.id == "edit.undo") return "nothing to undo";
    if (def.id == "edit.redo") return "nothing to redo";
    if (!document_) return "no map is open";
    if (transform_ || knife_) return "finish the current operation first";
    if (def.id.rfind("mesh.", 0) == 0 && !meshMode()) return "only in mesh mode";
    if (!selection_ || selection_->empty()) return "nothing selected";
    return "not possible here";
}

void MainWindow::actionRefused(const actions::ActionDef& def, const actions::ActionEnv& env, const nlohmann::json& params) {
    toast(plainLabel(def) + QStringLiteral(": ") + QString::fromStdString(whyNot(def, env, params)));
}

// ---- the net -----------------------------------------------------------------------------------------------------------------------------

MainWindow::Observed MainWindow::observe() const {
    Observed o;
    o.document = document_.get();
    if (selection_) o.selection = selection_->items();
    o.tool = static_cast<int>(tool_) * 16 + static_cast<int>(shape_);
    o.mesh = meshMode() ? 1 + static_cast<int>(meshElement()) : 0;
    o.modes = (clip_ ? 1 : 0) | (measure_ ? 2 : 0) | (knife_ ? 4 : 0) | (uv_ ? 8 : 0) | (transform_ ? 16 : 0) | (box_ ? 32 : 0) | (pipette_ ? 64 : 0) |
              (uvLock_ ? 128 : 0);
    o.points = (clip_ ? clip_->pts.size() : 0) + (measure_ ? measure_->pts.size() : 0) + (knife_ ? knife_->points.size() : 0);
    o.originSel = originSel_;
    o.texture = activeTexture_;
    o.hidden = hide_.keys.size() + hide_.rules.size() * 1000;
    for (const tools::HideRule& r : hide_.rules) o.hidden = o.hidden * 2 + (r.enabled ? 1 : 0);
    for (const ViewportPanel& p : panels_) {
        if (!p.window) continue;
        const render::Camera& cam = p.window->rig().active();
        o.views.push_back({p.window->rig().settings(), cam.eye(), cam.target(), p.container && p.container->isVisible()});
    }
    o.activeView = activeViewport();
    if (dockManager_)
        for (ads::CDockWidget* d : dockManager_->dockWidgetsMap()) o.docks.push_back(d->isClosed() ? 0 : d->isCurrentTab() ? 2 : 1);
    o.toasts = toastsPosted();
    o.fullScreen = isFullScreen();
    o.title = windowTitle();
    return o;
}

void MainWindow::actionObserved(const actions::ActionDef& def, actions::ActionEnv& env, const actions::Invocation& inv, bool before) {
    if (before) {
        if (feedbackDepth_++ > 0) return;
        // only what a key, a menu, a button or the palette starts: a mouse gesture answers with what it drags or picks
        feedbackJudged_ = inv.event.type == actions::InputEvent::Type::KeyPress && !inv.event.autoRepeat &&
                          (def.kind == actions::ActionKind::Trigger || def.kind == actions::ActionKind::Toggle);
        if (!feedbackJudged_) return;
        feedbackBefore_ = observe();
        feedbackStatus_ = statusBar()->currentMessage();
        statusBar()->clearMessage();   // so what the action says is told from what was there
        if (!dialogWatch_) {
            dialogWatch_ = new DialogWatch(this);
            qApp->installEventFilter(dialogWatch_);
        }
        dialogsBefore_ = static_cast<DialogWatch*>(dialogWatch_)->shown;
        return;
    }
    if (--feedbackDepth_ > 0 || !feedbackJudged_) return;
    feedbackJudged_ = false;
    const QString said = statusBar()->currentMessage();
    if (said.isEmpty() && !feedbackStatus_.isEmpty()) statusBar()->showMessage(feedbackStatus_, 4000);
    const bool changed = !(observe() == feedbackBefore_) || static_cast<DialogWatch*>(dialogWatch_)->shown != dialogsBefore_;
    if (def.toastResult && observe().toasts == feedbackBefore_.toasts) {
        toast(said.isEmpty() ? plainLabel(def) : said);
    } else if (!changed && !def.silentOk) {
        const bool on = def.checked && def.checked(env, inv.params);   // a toggle that shows its state has answered
        if (!on) toast(!said.isEmpty() ? said : plainLabel(def) + QStringLiteral(": nothing to do"));
    }
}

void MainWindow::setupFeedback() {
    registry_.setObserver([this](const actions::ActionDef& def, actions::ActionEnv& env, const actions::Invocation& inv, bool before) { actionObserved(def, env, inv, before); });
    checkTimer_.setSingleShot(true);
    checkTimer_.setInterval(500);
    QObject::connect(&checkTimer_, &QTimer::timeout, this, [this] { runMapCheck(); });
    QObject::connect(this, &MainWindow::documentChanged, this, [this] { checkTimer_.start(); });
    QObject::connect(this, &MainWindow::assetsRootChanged, this, [this] { checkTimer_.start(); });
    router_.setRefused([this](const actions::ActionDef& def, const nlohmann::json& params, actions::ActionEnv& env) { actionRefused(def, env, params); });
    // results that are not in the picture always say so
    for (const char* id : {"edit.copy", "edit.cut", "edit.paste", "edit.undo", "edit.redo", "file.save", "file.save_as", "snap.toggle", "snap.grid_size", "grid.larger", "grid.smaller",
                           "grid.set", "camera.bookmark.save", "edit.selection_set.save", "texture.copy_uv", "texture.lift"})
        if (actions::ActionDef* d = registry_.edit(id)) d->toastResult = true;
    // choosing what is already chosen, or leaving what is not there, changes nothing and needs no word
    for (const char* id : {"tool.set", "gizmo.mode", "mesh.element", "shape.set", "view.render_mode", "camera.mode", "view.layout", "transform.axis", "help.keys", "help.keys_toggle",
                           "box.cancel", "transform.cancel", "transform.confirm", "view.command_palette", "view.next_viewport", "view.frame_all", "view.frame_selection",
                           "camera.bookmark.recall"})
        if (actions::ActionDef* d = registry_.edit(id)) d->silentOk = true;
}

// ---- the pointer's coordinates ------------------------------------------------------------------------------------------------------------

void MainWindow::updatePointerCoords(size_t index, QPointF p) {
    if (!statusFields_ || index >= panels_.size() || !panels_[index].window) return;
    if (std::abs(p.x() - coordsAt_.x()) + std::abs(p.y() - coordsAt_.y()) < 3) return;
    coordsAt_ = p;
    render::ViewportWindow* vp = panels_[index].window;
    const render::Ray ray = rayAt(vp->currentView(), vp->size(), p);
    std::optional<render::Vec3> at;
    if (render::isOrthoMode(vp->rig().mode())) {   // a 2D view: the two axes it shows (the plane through the origin)
        const render::Vec3 f = vp->rig().active().basis().forward;
        const double denom = render::dot(f, ray.dir);
        if (std::abs(denom) > 1e-6) at = ray.origin + ray.dir * (-render::dot(f, ray.origin) / denom);
    } else {
        if (picker_)
            if (const auto hit = picker_->pick(ray, pickOptions())) at = hit->point;
        if (!at && std::abs(ray.dir.y) > 1e-6 && -ray.origin.y / ray.dir.y > 0) at = ray.origin + ray.dir * (-ray.origin.y / ray.dir.y);   // the ground
    }
    statusFields_->setPointer(at ? QString::fromStdString(tools::coordsText({at->x, at->y, at->z}, render::snapStep(vp->rig().settings()))) : QString());
}

// ---- map problems --------------------------------------------------------------------------------------------------------------------------

void MainWindow::runMapCheck() {
    checkTimer_.stop();
    std::vector<tools::MapProblem> found;
    if (document_) {
        tools::MapCheckContext context;
        context.definitions = entityDefs_.get();
        context.assetsRoot = assetsRoot_;
        if (profile_) context.profile = *profile_;
        else context.assetsRoot.clear();   // without a profile the texture folders are unknown
        const std::filesystem::path root = context.assetsRoot;
        if (!root.empty())
            context.graph = [root](const std::string& rel) {
                const graph::GraphInfo info = graph::graphInfo(root, rel);
                if (info.state == graph::CompileState::Missing) return tools::MapCheckContext::GraphState{true, "is missing"};
                if (info.state == graph::CompileState::Broken) return tools::MapCheckContext::GraphState{true, "cannot be read"};
                if (info.state != graph::CompileState::Compiled) return tools::MapCheckContext::GraphState{false, "is not compiled"};
                return tools::MapCheckContext::GraphState{};
            };
        found = tools::checkMap(*document_, context);
    }
    problems_ = std::move(found);
    if (messagesPanel_) messagesPanel_->setProblems(problems_);
    if (statusFields_) statusFields_->setProblems(QString::fromStdString(tools::problemSummary(problems_)));
}

bool MainWindow::selectProblem(size_t index) {
    if (!document_ || index >= problems_.size() || problems_[index].select.empty()) return false;
    selection_->selectMany(*document_, problems_[index].select);
    if (selection_->empty()) return false;
    refreshOutline();
    frameItems(true);
    return true;
}

void MainWindow::showMessagesPanel() {
    if (!messagesDock_) return;
    messagesDock_->toggleView(true);
    messagesDock_->setAsCurrentTab();
}

} // namespace native::ui
