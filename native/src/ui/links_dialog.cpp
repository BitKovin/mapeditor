// ui/links_dialog -- see links_dialog.h.
#include "ui/links_dialog.h"

#include <QLabel>
#include <QListWidget>
#include <QShowEvent>
#include <QVBoxLayout>

#include "tools/entity_links.h"
#include "tools/select_ops.h"
#include "ui/main_window.h"

namespace native::ui {

LinksDialog::LinksDialog(MainWindow& window) : QDialog(&window), win_(window) {
    setObjectName(QStringLiteral("entityLinks"));
    setWindowTitle(QStringLiteral("Entity links"));
    auto* v = new QVBoxLayout(this);
    of_ = new QLabel(this);
    of_->setObjectName(QStringLiteral("of"));
    v->addWidget(of_);
    const auto list = [&](const QString& name, const QString& title) {
        v->addWidget(new QLabel(title, this));
        auto* l = new QListWidget(this);
        l->setObjectName(name);
        v->addWidget(l, 1);
        connect(l, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
            const QString id = item->data(Qt::UserRole).toString();
            if (!id.isEmpty()) win_.jumpToEntity(id.toStdString());
        });
        return l;
    };
    out_ = list(QStringLiteral("out"), QStringLiteral("Targets (double-click to go there)"));
    in_ = list(QStringLiteral("in"), QStringLiteral("Targeted by"));
    resize(420, 420);
    connect(&win_, &MainWindow::selectionChanged, this, [this] { if (isVisible()) refresh(); });
    connect(&win_, &MainWindow::documentChanged, this, [this] { if (isVisible()) refresh(); });
    connect(&win_, &MainWindow::documentEdited, this, [this] { if (isVisible()) refresh(); });
}

void LinksDialog::showEvent(QShowEvent* event) {
    refresh();
    QDialog::showEvent(event);
}

void LinksDialog::refresh() {
    out_->clear();
    in_->clear();
    const std::vector<std::string> ids = win_.document() ? tools::selectedEntityIds(*win_.document(), win_.selection().items()) : std::vector<std::string>{};
    if (ids.empty()) {
        of_->setText(QStringLiteral("Select an entity to see its links."));
        return;
    }
    const std::string id = ids.back();   // the primary one
    of_->setText(QStringLiteral("Links of %1").arg(QString::fromStdString(id)));
    const tools::EntityLinks links = tools::entityLinks(*win_.document(), id);
    const auto fill = [](QListWidget* list, const std::vector<tools::EntityLink>& from) {
        for (const tools::EntityLink& l : from) {
            auto* item = new QListWidgetItem(QString::fromStdString(l.key + ": " + l.label) + (l.here ? QString() : QStringLiteral("  (inside a prefab)")), list);
            item->setData(Qt::UserRole, l.here ? QString::fromStdString(l.entityId) : QString());
        }
    };
    fill(out_, links.out);
    fill(in_, links.in);
}

} // namespace native::ui
