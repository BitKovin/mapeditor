// ui/mesh_panel -- see mesh_panel.h.
#include "ui/mesh_panel.h"

#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStatusBar>
#include <QVBoxLayout>

#include <map>

#include "ui/app_actions.h"
#include "ui/main_window.h"

namespace native::ui {

namespace {

// The groups in the order the panel shows them (mesh_panel_model groups every op; an empty group gets no title).
const char* const kGroups[] = {"Select", "Add geometry", "Cut", "Clean up", "Normals", "Other"};

// The key chip: a small framed label next to the button (the code has no shared key-chip style yet).
void styleChip(QLabel* chip) {
    chip->setStyleSheet(QStringLiteral("QLabel { border: 1px solid palette(mid); border-radius: 3px; padding: 0 4px; }"));
}

} // namespace

MeshPanel::MeshPanel(MainWindow& window, QWidget* parent) : QWidget(parent), win_(window) {
    setObjectName(QStringLiteral("MeshPanel"));
    layout_ = new QVBoxLayout(this);
    layout_->setContentsMargins(6, 6, 6, 6);
    hint_ = new QLabel(QStringLiteral("Enter mesh mode (Tab) to use these"), this);
    hint_->setObjectName(QStringLiteral("hint"));
    hint_->setWordWrap(true);
    layout_->addWidget(hint_);
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("meshScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    body_ = new QWidget(scroll);
    scroll->setWidget(body_);
    layout_->addWidget(scroll, 1);

    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    timer_->setInterval(0);
    QObject::connect(timer_, &QTimer::timeout, this, [this] {
        if (rows_.empty()) rebuild();   // the first turn after the window is built makes the rows (a keymap change remakes them)
        else refreshEnabled();
    });
    const auto later = [this] { timer_->start(); };
    QObject::connect(&win_, &MainWindow::keymapChanged, this, [this] { rebuild(); });
    QObject::connect(&win_, &MainWindow::selectionChanged, this, later);
    QObject::connect(&win_, &MainWindow::toolLineChanged, this, later);
    later();   // the window is still being built (no selection, no registry yet): the rows are made when it is up
}

QWidget* MeshPanel::part(const QString& objectName) const { return findChild<QWidget*>(objectName); }

void MeshPanel::rebuild() {
    // drop the old rows
    QLayout* old = body_->layout();
    if (old) {
        QLayoutItem* item = nullptr;
        while ((item = old->takeAt(0)) != nullptr) {
            if (QWidget* w = item->widget()) delete w;
            delete item;
        }
        delete old;
    }
    rows_.clear();
    auto* v = new QVBoxLayout(body_);
    v->setContentsMargins(0, 0, 0, 0);

    const std::vector<MeshOp> ops = meshOps(win_.registry(), win_.keymap());
    // the object name suffix of an op: "mesh.flip" when the action is one button, "mesh.element:2" for the n-th of its ops (0-based)
    std::map<std::string, int> counts;
    for (const MeshOp& op : ops) ++counts[op.action];
    std::map<std::string, int> seen;

    for (const char* group : kGroups) {
        std::vector<const MeshOp*> inGroup;
        for (const MeshOp& op : ops)
            if (op.group == group) inGroup.push_back(&op);
        if (inGroup.empty()) continue;
        auto* title = new QLabel(QString::fromUtf8(group), body_);
        QFont f = title->font();
        f.setBold(true);
        title->setFont(f);
        v->addWidget(title);
        for (const MeshOp* op : inGroup) {
            const int n = seen[op->action]++;
            const QString suffix = counts[op->action] > 1 ? QStringLiteral(":%1").arg(n) : QString();
            auto* row = new QWidget(body_);
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            auto* button = new QPushButton(QString::fromStdString(op->label), row);
            button->setObjectName(QStringLiteral("op:") + QString::fromStdString(op->action) + suffix);
            button->setToolTip(QString::fromStdString(op->tip) +
                               (op->keys.empty() ? QString() : QStringLiteral(" (") + QString::fromStdString(op->keys) + QStringLiteral(")")));
            h->addWidget(button, 1);
            auto* chip = new QLabel(QString::fromStdString(op->keys), row);
            chip->setObjectName(QStringLiteral("keys:") + QString::fromStdString(op->action) + suffix);
            chip->setVisible(!op->keys.empty());
            styleChip(chip);
            h->addWidget(chip, 0, Qt::AlignRight | Qt::AlignVCenter);
            v->addWidget(row);
            Row r;
            r.op = *op;
            r.button = button;
            r.chip = chip;
            const size_t index = rows_.size();
            rows_.push_back(r);
            QObject::connect(button, &QPushButton::clicked, this, [this, index] { runOp(rows_[index].op); });
        }
    }
    v->addStretch(1);
    refreshEnabled();
}

void MeshPanel::refreshEnabled() {
    const bool mesh = win_.meshMode();
    hint_->setVisible(!mesh);
    UiEnv ui = win_.uiEnv();
    const actions::ActionEnv env{&ui};
    for (Row& r : rows_) {
        const actions::ActionDef* def = win_.registry().find(r.op.action);
        r.button->setEnabled(mesh && def && win_.registry().isEnabled(*def, env, r.op.params));
    }
}

void MeshPanel::runOp(const MeshOp& op) {
    UiEnv ui = win_.uiEnv();
    actions::ActionEnv env{&ui};
    if (!win_.registry().run(op.action, env, op.params) && win_.statusBar())
        win_.statusBar()->showMessage(QString::fromStdString(op.label) + QStringLiteral(" is not available here"), 3000);
}

void MeshPanel::refreshNow() { rebuild(); }

} // namespace native::ui
