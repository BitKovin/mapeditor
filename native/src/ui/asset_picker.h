// ui/asset_picker -- the "..." dialog of an asset field (DX.6): a searchable list of the files under the game folder, a Browse button
// for a file inside the game folder, and the relative path the user chose. The tests build it but never exec() it.
// Thread: UI thread only.
// Spec: 15_DEVELOPER_EXPERIENCE.md §4.1.
#pragma once

#include <QDialog>
#include <QString>

#include <string>
#include <vector>

class QLabel;
class QLineEdit;
class QListWidget;

namespace native::ui {

class AssetPicker : public QDialog {
    Q_OBJECT
public:
    AssetPicker(const QString& root, const std::vector<std::string>& exts, const QString& current, QWidget* parent = nullptr);

    // The chosen file, relative to the game folder with '/' separators (empty = none): the selected list item, or the file Browse chose.
    QString chosen() const;
    // Types into the search field and refills the list (tests).
    void setSearch(const QString& text);

private:
    void refill();

    QString root_;
    std::vector<std::string> exts_;
    QString browsed_;   // the relative path of a file chosen with Browse
    QLineEdit* search_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* error_ = nullptr;
};

} // namespace native::ui
