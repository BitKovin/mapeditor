// graph/palette_widget -- searchable list of the nodes that can be added to a graph (categories from the rgraph library plus the engine API).
// Thread: UI thread only.
#pragma once

#include <QWidget>

#include <rgraph/rgraph.h>

class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace native::graph {

class PaletteWidget : public QWidget {
    Q_OBJECT
public:
    explicit PaletteWidget(QWidget* parent = nullptr);
    /// openCategory: shown expanded (the selected entity's section); the others start closed.
    void setEntries(std::vector<rgraph::PaletteEntry> entries, const QString& openCategory = QString());
    void focusSearch();
    int visibleCount() const;
    /// MIME type of a drag from the list: the entry's index (the canvas asks entryAt for it when the drop comes).
    static constexpr const char* kMime = "application/x-mapeditor-graph-palette";
    const rgraph::PaletteEntry* entryAt(int index) const { return index >= 0 && static_cast<size_t>(index) < entries_.size() ? &entries_[static_cast<size_t>(index)] : nullptr; }

Q_SIGNALS:
    void chosen(const rgraph::PaletteEntry& entry);

private:
    void refilter();
    void activate(QTreeWidgetItem* item);

    QLineEdit* search_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    std::vector<rgraph::PaletteEntry> entries_;
    QString open_;
};

} // namespace native::graph
