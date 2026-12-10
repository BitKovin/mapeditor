#include "graph/palette_widget.h"

#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <QMimeData>
#include <map>

namespace native::graph {

namespace {
// The list of nodes: a drag carries the index of the entry, the canvas places it where it is dropped.
class PaletteTree : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
protected:
    QMimeData* mimeData(const QList<QTreeWidgetItem*>& items) const override {
        auto* m = new QMimeData();
        if (!items.isEmpty() && items.first()->parent()) m->setData(QString::fromLatin1(PaletteWidget::kMime), QByteArray::number(items.first()->data(0, Qt::UserRole).toInt()));
        return m;
    }
};
} // namespace

PaletteWidget::PaletteWidget(QWidget* parent) : QWidget(parent) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Search nodes..."));
    search_->setClearButtonEnabled(true);
    tree_ = new PaletteTree(this);
    tree_->setDragEnabled(true);
    tree_->setDragDropMode(QAbstractItemView::DragOnly);
    tree_->setHeaderHidden(true);
    tree_->setRootIsDecorated(true);
    tree_->setUniformRowHeights(true);
    lay->addWidget(search_);
    lay->addWidget(tree_, 1);
    connect(search_, &QLineEdit::textChanged, this, [this] { refilter(); });
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it, int) { activate(it); });
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it, int) { if (it->parent() == nullptr) it->setExpanded(!it->isExpanded()); });
    connect(search_, &QLineEdit::returnPressed, this, [this] {
        for (QTreeWidgetItemIterator it(tree_); *it; ++it) if ((*it)->parent() && !(*it)->isHidden()) { activate(*it); return; }
    });
}

void PaletteWidget::setEntries(std::vector<rgraph::PaletteEntry> entries, const QString& openCategory) {
    entries_ = std::move(entries);
    open_ = openCategory;
    refilter();
}

void PaletteWidget::focusSearch() {
    search_->setFocus();
    search_->selectAll();
}

void PaletteWidget::refilter() {
    const QString q = search_->text().trimmed();
    const QStringList words = q.split(' ', Qt::SkipEmptyParts);
    tree_->clear();
    std::map<std::string, QTreeWidgetItem*> cats;
    for (size_t i = 0; i < entries_.size(); ++i) {
        const rgraph::PaletteEntry& e = entries_[i];
        const QString hay = QString::fromStdString(e.title + " " + e.category + " " + e.keywords).toLower();
        bool all = true;
        for (const QString& w : words) if (!hay.contains(w.toLower())) all = false;
        if (!all) continue;
        QTreeWidgetItem*& cat = cats[e.category];
        if (!cat) {
            cat = new QTreeWidgetItem(tree_, QStringList(QString::fromStdString(e.category)));
            if (!open_.isEmpty() && cat->text(0) == open_) { QFont f = cat->font(0); f.setBold(true); cat->setFont(0, f); }
        }
        auto* item = new QTreeWidgetItem(cat, QStringList(QString::fromStdString(e.title)));
        item->setData(0, Qt::UserRole, static_cast<int>(i));
        item->setToolTip(0, QString::fromStdString(e.keywords));
    }
    if (!words.isEmpty()) tree_->expandAll();
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        if (!open_.isEmpty() && tree_->topLevelItem(i)->text(0) == open_) tree_->topLevelItem(i)->setExpanded(true);
}

int PaletteWidget::visibleCount() const {
    int n = 0;
    for (QTreeWidgetItemIterator it(tree_); *it; ++it) if ((*it)->parent()) ++n;
    return n;
}

void PaletteWidget::activate(QTreeWidgetItem* item) {
    if (!item || !item->parent()) return;
    const int i = item->data(0, Qt::UserRole).toInt();
    if (i >= 0 && static_cast<size_t>(i) < entries_.size()) Q_EMIT chosen(entries_[static_cast<size_t>(i)]);
}

} // namespace native::graph
