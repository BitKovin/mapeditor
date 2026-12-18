// ui/graph_picker -- see graph_picker.h.
#include "ui/graph_picker.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QProcess>
#include <QPushButton>
#include <QFileInfo>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <chrono>

#include "graph/graph_info.h"

namespace native::ui {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

// The first part of the status line: "compiled", "out of date", "not compiled" or "cannot be read" (the error of a broken graph
// stays in the preview, not in the column).
QString stateText(const graph::GraphInfo& info) {
    const QString full = qs(graph::graphStatusText(info, 0));
    if (full.startsWith(QStringLiteral("cannot be read"))) return QStringLiteral("cannot be read");
    return full.split(QStringLiteral(" \xC2\xB7 ")).first();
}

// A file_time_type as a local date and time (the picker only shows it).
QString modifiedText(const std::filesystem::file_time_type& t) {
    if (t.time_since_epoch().count() == 0) return QString();
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        t - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
    const qint64 ms = std::chrono::duration_cast<std::chrono::milliseconds>(sys.time_since_epoch()).count();
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

} // namespace

GraphPicker::GraphPicker(const QString& root, std::vector<graph::GraphEntry> entries, const QString& title, const QString& current,
                         QWidget* parent)
    : QDialog(parent), root_(root), all_(std::move(entries)) {
    setWindowTitle(title);
    auto* layout = new QVBoxLayout(this);

    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("graphSearch"));
    search_->setPlaceholderText(QStringLiteral("Search"));
    layout->addWidget(search_);

    list_ = new QTreeWidget(this);
    list_->setObjectName(QStringLiteral("graphList"));
    list_->setColumnCount(6);
    list_->setHeaderLabels({QStringLiteral("Name"), QStringLiteral("Folder"), QStringLiteral("Variables"),
                            QStringLiteral("Used"), QStringLiteral("State"), QStringLiteral("Modified")});
    list_->setRootIsDecorated(false);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(list_);

    preview_ = new QLabel(this);
    preview_->setObjectName(QStringLiteral("graphPreview"));
    preview_->setWordWrap(true);
    layout->addWidget(preview_);

    auto* buttons = new QHBoxLayout;
    auto* fresh = new QPushButton(QStringLiteral("+ New graph"), this);
    fresh->setObjectName(QStringLiteral("graphNew"));
    buttons->addWidget(fresh);
    buttons->addStretch(1);
    open_ = new QPushButton(QStringLiteral("Open in editor"), this);
    open_->setObjectName(QStringLiteral("graphOpen"));
    buttons->addWidget(open_);
    use_ = new QPushButton(QStringLiteral("Use graph"), this);
    use_->setObjectName(QStringLiteral("graphUse"));
    use_->setDefault(true);
    buttons->addWidget(use_);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"), this);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    QObject::connect(search_, &QLineEdit::textChanged, this, [this] { refill(); });
    QObject::connect(list_, &QTreeWidget::itemDoubleClicked, this, [this] {
        if (!selectedRel().isEmpty()) {
            choice_ = Choice::Use;
            accept();
        }
    });
    QObject::connect(list_, &QTreeWidget::itemSelectionChanged, this, [this] { updatePreview(); });
    QObject::connect(list_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& p) {
        QTreeWidgetItem* item = list_->itemAt(p);
        if (!item) return;
        item->setSelected(true);
        const QString rel = item->data(0, Qt::UserRole).toString();
        for (const graph::GraphEntry& e : all_) {
            if (qs(e.rel) == rel) {
                QMenu* menu = contextMenuFor(e);
                menu->exec(list_->viewport()->mapToGlobal(p));
                delete menu;
                break;
            }
        }
    });
    QObject::connect(fresh, &QPushButton::clicked, this, [this] {
        choice_ = Choice::New;
        accept();
    });
    QObject::connect(open_, &QPushButton::clicked, this, [this] {
        choice_ = Choice::Open;
        accept();
    });
    QObject::connect(use_, &QPushButton::clicked, this, [this] {
        choice_ = Choice::Use;
        accept();
    });
    QObject::connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    refill();
    for (int i = 0; i < list_->topLevelItemCount(); ++i)   // the current graph is selected and scrolled to
        if (list_->topLevelItem(i)->data(0, Qt::UserRole).toString() == current) {
            list_->setCurrentItem(list_->topLevelItem(i));
            break;
        }
    updatePreview();
}

QString GraphPicker::chosen() const {
    return selectedRel();
}

void GraphPicker::setSearch(const QString& text) {
    search_->setText(text);
}

int GraphPicker::rowCount() const {
    return list_->topLevelItemCount();
}

QMenu* GraphPicker::contextMenuFor(const graph::GraphEntry& entry) {
    auto* menu = new QMenu(list_);
    auto* dup = menu->addAction(QStringLiteral("Duplicate"));
    dup->setObjectName(QStringLiteral("graphDuplicate"));
    QObject::connect(dup, &QAction::triggered, this, [this] {
        choice_ = Choice::Duplicate;
        accept();
    });
    auto* ren = menu->addAction(QStringLiteral("Rename\xE2\x80\xA6"));
    ren->setObjectName(QStringLiteral("graphRename"));
    QObject::connect(ren, &QAction::triggered, this, [this] {
        choice_ = Choice::Rename;
        accept();
    });
    auto* reveal = menu->addAction(QStringLiteral("Reveal in Explorer"));
    reveal->setObjectName(QStringLiteral("graphReveal"));
    const QString full = root_.isEmpty() ? QString() : QFileInfo(root_ + QStringLiteral("/") + qs(entry.rel)).absoluteFilePath();
    reveal->setEnabled(!full.isEmpty());
    QObject::connect(reveal, &QAction::triggered, this, [full] {
        QProcess::startDetached(QStringLiteral("explorer"), {QStringLiteral("/select,"), QFileInfo(full).absoluteFilePath()});
    });
    return menu;
}

QString GraphPicker::selectedRel() const {
    QTreeWidgetItem* item = list_->currentItem();
    return item ? item->data(0, Qt::UserRole).toString() : QString();
}

void GraphPicker::refill() {
    const QString keep = selectedRel();
    list_->clear();
    const QString needle = search_->text();
    for (const graph::GraphEntry& e : all_) {
        if (!needle.isEmpty() && !qs(e.rel).contains(needle, Qt::CaseInsensitive)) continue;
        auto* item = new QTreeWidgetItem(list_);
        item->setText(0, qs(e.name));
        item->setText(1, qs(e.folder));
        item->setText(2, QString::number(e.info.variables));
        item->setText(3, QString::number(e.users));
        item->setText(4, stateText(e.info));
        item->setText(5, modifiedText(e.modified));
        item->setData(0, Qt::UserRole, qs(e.rel));
        if (qs(e.rel) == keep) list_->setCurrentItem(item);
    }
    list_->header()->setStretchLastSection(true);
}

void GraphPicker::updatePreview() {
    const QString rel = selectedRel();
    const graph::GraphEntry* entry = nullptr;
    for (const graph::GraphEntry& e : all_)
        if (qs(e.rel) == rel) entry = &e;
    use_->setEnabled(entry != nullptr);
    open_->setEnabled(entry != nullptr);
    if (!entry) {
        preview_->setText(QStringLiteral("No graph selected"));
        return;
    }
    if (entry->info.state == graph::CompileState::Broken) {
        preview_->setText(QStringLiteral("cannot be read: ") + qs(entry->info.error));
        return;
    }
    const int v = entry->info.variables;
    QString s = QString::number(v) + (v == 1 ? QStringLiteral(" variable") : QStringLiteral(" variables"));
    s += QStringLiteral(" (") + QString::number(entry->info.exposed) + QStringLiteral(" exposed)");
    s += QStringLiteral(" \xC2\xB7 used by ") + QString::number(entry->users);
    s += entry->users == 1 ? QStringLiteral(" entity") : QStringLiteral(" entities");
    preview_->setText(s);
}

} // namespace native::ui
