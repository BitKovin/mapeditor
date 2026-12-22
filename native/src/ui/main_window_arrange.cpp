// ui/main_window_arrange -- the window side of tools/arrange (Edit > Arrange) and the two array dialogs.
#include "ui/main_window.h"

#include <QCursor>

#include <set>

#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QComboBox>

#include "tools/arrange.h"
#include "tools/entity_links.h"
#include "tools/select_ops.h"
#include "ui/links_dialog.h"
#include "render/line_vertex.h"
#include "render/picking.h"
#include "render/viewport_window.h"
#include "ui/view_helpers.h"
#include <QStatusBar>

namespace native::ui {

namespace {

tools::ArrangeContext contextOf(const MainWindow& w, bool lockUv) {
    tools::ArrangeContext c;
    c.defs = w.entityDefinitions();
    c.lockUv = lockUv;
    return c;
}

} // namespace

bool MainWindow::arraySelected(int count, const core::Vec3& step) {
    if (!document_) return false;
    return applyEdit(tools::arrayCopies(document_, selection_->items(), count, {step.x, step.y, step.z}, contextOf(*this, uvLock_)));
}

bool MainWindow::radialArraySelected(int count, int axis, double degrees, const core::Vec3& centre) {
    if (!document_) return false;
    return applyEdit(tools::radialCopies(document_, selection_->items(), count, axis, degrees, {centre.x, centre.y, centre.z}, contextOf(*this, uvLock_)));
}

bool MainWindow::mirrorCopySelected(int axis) {
    if (!document_) return false;
    return applyEdit(tools::mirrorCopy(document_, selection_->items(), axis, contextOf(*this, uvLock_)));
}

bool MainWindow::alignSelected(int axis, tools::AlignTo to) {
    if (!document_) return false;
    return applyEdit(tools::alignObjects(document_, selection_->items(), axis, to, contextOf(*this, uvLock_)), false);
}

bool MainWindow::distributeSelected(int axis) {
    if (!document_) return false;
    return applyEdit(tools::distributeObjects(document_, selection_->items(), axis, contextOf(*this, uvLock_)), false);
}

bool MainWindow::originToCentreSelected() {
    if (!document_) return false;
    return applyEdit(tools::originToCentre(document_, selection_->items()), false);
}

void MainWindow::setPivot(const tools::V3& at) {
    tempPivot_ = at;
    statusBar()->showMessage(QStringLiteral("Pivot set at %1 %2 %3: rotate, scale and flip turn around it. Edit > Arrange > Clear pivot removes it.")
                                 .arg(at[0]).arg(at[1]).arg(at[2]), 6000);
    refreshGizmos();
}

void MainWindow::clearPivot() {
    if (!tempPivot_) return;
    tempPivot_.reset();
    statusBar()->showMessage(QStringLiteral("Pivot cleared: the middle of the selection again."), 3000);
    refreshGizmos();
}

bool MainWindow::setPivotAtPointer() {
    render::ViewportWindow* vp = activeViewport();
    if (!document_ || !vp) return false;
    const QPoint local = vp->mapFromGlobal(QCursor::pos());
    if (!QRect(QPoint(0, 0), vp->size()).contains(local)) {
        statusBar()->showMessage(QStringLiteral("Set pivot: put the pointer over a viewport first"), 5000);
        return false;
    }
    const QPointF p(local);
    const render::Ray ray = rayAt(vp->currentView(), vp->size(), p);
    const std::optional<render::PickHit> hit = picker_ ? picker_->pick(ray, pickOptions()) : std::nullopt;
    if (hit && !hit->brushId.empty()) {   // a corner of the brush under the pointer
        const int ei = document_->findEntity(hit->entityId);
        if (ei >= 0) {
            for (const auto& brush : document_->entities[static_cast<size_t>(ei)]->brushes) {
                if (brush->brush.id != hit->brushId) continue;
                for (const core::Vec3& v : brush->brush.vertices) {
                    const tools::Pixel s = screenOf(vp->currentView(), vp->size(), {v.x, v.y, v.z});
                    if (std::hypot(s.x - p.x(), s.y - p.y()) <= 9) {
                        setPivot({v.x, v.y, v.z});
                        return true;
                    }
                }
            }
        }
    }
    const render::Vec3 o = placementPoint(std::string(), &ray, nullptr, placementStep(vp));
    setPivot({o.x, o.y, o.z});
    return true;
}

bool MainWindow::originToPivotSelected() {
    if (!document_ || !tempPivot_) return false;
    return applyEdit(tools::originToPoint(document_, selection_->items(), *tempPivot_), false);
}

void MainWindow::setLinkedViews(bool on) {
    linkViews_ = on;
    if (on && active_ >= 0) syncLinkedViews(static_cast<size_t>(active_));
    statusBar()->showMessage(on ? QStringLiteral("2D views linked: they pan and zoom together") : QStringLiteral("2D views are on their own again"), 3000);
}

void MainWindow::syncLinkedViews(size_t from) {
    if (!linkViews_ || syncingViews_ || from >= panels_.size() || !panels_[from].window) return;
    syncingViews_ = true;   // viewChanged of a follower comes back here
    for (size_t i = 0; i < panels_.size(); ++i)
        if (i != from && panels_[i].window && render::syncOrthoView(panels_[from].window->rig(), panels_[i].window->rig())) panels_[i].window->viewChanged();
    syncingViews_ = false;
}

bool MainWindow::walkMode() const {
    const render::ViewportWindow* vp = activeViewport();
    return vp && vp->rig().walking();
}

void MainWindow::setWalkMode(bool on) {
    render::ViewportWindow* vp = activeViewport();
    if (!vp) return;
    if (!on) {
        vp->rig().setWalk({});
        statusBar()->showMessage(QStringLiteral("Flying again"), 3000);
        return;
    }
    if (vp->rig().mode() != render::CameraMode::Fly) vp->setCameraMode(render::CameraMode::Fly);
    // solid for walking: brushes, but not point entities, subtractive shapes or triggers
    vp->rig().setWalk([this](const render::Vec3& from, const render::Vec3& dir) -> std::optional<double> {
        if (!picker_ || !document_) return std::nullopt;
        render::PickOptions options = pickOptions();
        options.includeSubtractive = false;
        render::Vec3 at = from;
        double travelled = 0;
        for (int i = 0; i < 16; ++i) {
            const std::optional<render::PickHit> hit = picker_->pick({at, dir}, options);
            if (!hit) return std::nullopt;
            const int ei = document_->findEntity(hit->entityId);
            const bool trigger = ei >= 0 && document_->entities[static_cast<size_t>(ei)]->typed.classname.rfind("trigger", 0) == 0;
            if (!hit->pointEntity && !trigger) return travelled + hit->t;
            travelled += hit->t + 1e-3;
            at = hit->point + dir * 1e-3;
        }
        return std::nullopt;
    });
    vp->rig().settle();
    vp->viewChanged();
    statusBar()->showMessage(QStringLiteral("Walk mode: hold the right button, W A S D to walk, E to jump, Shift to run"), 8000);
}

void MainWindow::setXraySelection(bool on) {
    xray_ = on;
    statusBar()->showMessage(on ? QStringLiteral("X-ray: the selection shows through walls") : QStringLiteral("X-ray off"), 3000);
    refreshGizmos();
}

std::vector<render::LineVertex> MainWindow::xrayLines() const {
    std::vector<render::LineVertex> out;
    if (!xray_ || !document_) return out;
    const uint32_t color = render::packColor(1.0f, 0.62f, 0.15f, 0.8f);
    const auto edges = [&](const core::Brush& b) {
        for (const core::BrushFace& f : b.faces)
            for (size_t i = 0; i < f.loop.size(); ++i) {
                const uint32_t v = f.loop[i], w = f.loop[(i + 1) % f.loop.size()];
                if (v >= w) continue;   // every edge is walked once each way
                for (const core::Vec3& p : {b.vertices[v], b.vertices[w]}) out.push_back({{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}, color});
            }
    };
    std::set<const doc::BrushNode*> done;
    for (const doc::SelRef& s : selection_->items()) {
        if (!s.instancePath.empty()) continue;
        const int ei = document_->findEntity(s.entityId);
        if (ei < 0) continue;
        for (const auto& node : document_->entities[static_cast<size_t>(ei)]->brushes)
            if ((s.brushId.empty() || node->brush.id == s.brushId) && done.insert(node.get()).second) edges(node->brush);
    }
    return out;
}

QDialog* MainWindow::openArrayDialog(bool radial, bool show) {
    auto* d = new QDialog(this);
    d->setObjectName(radial ? QStringLiteral("radialArrayDialog") : QStringLiteral("arrayDialog"));
    d->setWindowTitle(radial ? QStringLiteral("Radial array") : QStringLiteral("Array"));
    d->setAttribute(Qt::WA_DeleteOnClose);
    auto* form = new QFormLayout(d);
    auto* count = new QSpinBox(d);
    count->setObjectName(QStringLiteral("count"));
    count->setRange(1, 500);
    count->setValue(radial ? 5 : 3);
    form->addRow(QStringLiteral("Copies"), count);
    const auto number = [&](const QString& name, const QString& label, double value) {
        auto* s = new QDoubleSpinBox(d);
        s->setObjectName(name);
        s->setRange(-100000, 100000);
        s->setDecimals(3);
        s->setValue(value);
        form->addRow(label, s);
        return s;
    };
    QDoubleSpinBox *x = nullptr, *y = nullptr, *z = nullptr, *degrees = nullptr;
    QComboBox* axis = nullptr;
    if (radial) {
        axis = new QComboBox(d);
        axis->setObjectName(QStringLiteral("axis"));
        axis->addItems({QStringLiteral("X"), QStringLiteral("Y (up)"), QStringLiteral("Z")});
        axis->setCurrentIndex(1);
        form->addRow(QStringLiteral("Around"), axis);
        degrees = number(QStringLiteral("degrees"), QStringLiteral("Angle"), 360);
        const render::Vec3 at = tempPivot_ ? render::Vec3{(*tempPivot_)[0], (*tempPivot_)[1], (*tempPivot_)[2]} : placementPoint(std::string());   // the pivot, else where the view looks
        x = number(QStringLiteral("x"), QStringLiteral("Centre X"), at.x);
        y = number(QStringLiteral("y"), QStringLiteral("Centre Y"), at.y);
        z = number(QStringLiteral("z"), QStringLiteral("Centre Z"), at.z);
    } else {
        // the first step offered: next to the selection along X
        tools::V3 lo, hi;
        const double width = document_ && tools::itemBounds(*document_, selection_->items(), lo, hi) && hi[0] > lo[0] ? hi[0] - lo[0] : 1.0;
        x = number(QStringLiteral("x"), QStringLiteral("Step X"), width);
        y = number(QStringLiteral("y"), QStringLiteral("Step Y (up)"), 0);
        z = number(QStringLiteral("z"), QStringLiteral("Step Z"), 0);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, d);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, d, [this, d, radial, count, axis, degrees, x, y, z] {
        const core::Vec3 v{x->value(), y->value(), z->value()};
        const bool done = radial ? radialArraySelected(count->value(), axis->currentIndex(), degrees->value(), v) : arraySelected(count->value(), v);
        if (done) d->accept();
    });
    if (show) d->open();
    return d;
}

LinksDialog* MainWindow::openEntityLinks(bool show) {
    if (!linksDialog_) linksDialog_ = new LinksDialog(*this);
    linksDialog_->refresh();
    if (show) {
        linksDialog_->show();
        linksDialog_->raise();
    }
    return linksDialog_;
}

bool MainWindow::jumpToEntity(const std::string& entityId) {
    if (!document_ || document_->findEntity(entityId) < 0) return false;
    selection_->select(doc::SelRef::entity(entityId));
    frameItems(true);
    return true;
}

bool MainWindow::copyEntityKeys() {
    if (!document_) return false;
    const std::vector<std::string> ids = tools::selectedEntityIds(*document_, selection_->items());
    const int ei = ids.empty() ? -1 : document_->findEntity(ids.back());
    if (ei < 0) {
        statusBar()->showMessage(QStringLiteral("Copy keys: select an entity"), 4000);
        return false;
    }
    keyClipboard_ = tools::copiedKeys(document_->entities[static_cast<size_t>(ei)]->typed);
    statusBar()->showMessage(QStringLiteral("Copied %1 key%2").arg(keyClipboard_.size()).arg(keyClipboard_.size() == 1 ? "" : "s"), 4000);
    return !keyClipboard_.empty();
}

bool MainWindow::pasteEntityKeys() {
    if (!document_) return false;
    return applyEdit(tools::pasteKeys(document_, selection_->items(), keyClipboard_), false);
}

} // namespace native::ui
