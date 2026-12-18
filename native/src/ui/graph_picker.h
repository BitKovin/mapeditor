// ui/graph_picker -- the "Choose..." window of a graph keyvalue (DX.8b): every graph of the game folder with its compile state,
// variables, users and modified time, a search field, a preview of the selection, and the buttons New / Open / Use plus a context
// menu with Duplicate / Rename / Reveal. The dialog edits nothing itself: it reports the Choice the user asked for (choice()) and
// the selected rel (chosen()); MainWindow does the work and may reopen the picker. The tests build it but never exec() it.
// Thread: UI thread only.
// Spec: 15_DEVELOPER_EXPERIENCE.md §4.3 (DX.8b).
#pragma once

#include <QDialog>
#include <QString>

#include <vector>

#include "graph/graph_catalog.h"

class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QTreeWidget;

namespace native::ui {

class GraphPicker : public QDialog {
    Q_OBJECT
public:
    // What the user asked for; MainWindow acts on it after exec().
    enum class Choice { None, Use, Open, New, Duplicate, Rename };

    GraphPicker(const QString& root, std::vector<graph::GraphEntry> entries, const QString& title, const QString& current,
                QWidget* parent = nullptr);

    // What the user chose (None until a button or menu action was taken).
    Choice choice() const { return choice_; }
    // The rel of the selected entry ('/' separators; empty = none selected).
    QString chosen() const;
    // Types into the search field and refills the list (tests).
    void setSearch(const QString& text);
    // How many rows the list shows now (tests).
    int rowCount() const;
    // The right-click menu of one entry (Duplicate / Rename / Reveal); the caller owns it (tests read it without running it).
    QMenu* contextMenuFor(const graph::GraphEntry& entry);

private:
    void refill();
    QString selectedRel() const;
    void updatePreview();

    QString root_;
    std::vector<graph::GraphEntry> all_;
    Choice choice_ = Choice::None;
    QLineEdit* search_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QLabel* preview_ = nullptr;
    QPushButton* use_ = nullptr;
    QPushButton* open_ = nullptr;
};

} // namespace native::ui
