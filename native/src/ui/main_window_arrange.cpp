// ui/main_window_arrange -- the window side of tools/arrange (Edit > Arrange) and the two array dialogs.
#include "ui/main_window.h"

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
        const render::Vec3 at = placementPoint(std::string());   // where the view looks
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
