// ui/texture_usage_dialog -- the textures of the map: how often each is used, which are missing from the game folder, which of the game's are not used, and
// replacing one by another (the whole map or the selection). Not modal: it follows the document.
// Thread: UI thread only.
#pragma once

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QTableWidget;

namespace native::ui {

class MainWindow;

class TextureUsageDialog : public QDialog {
    Q_OBJECT
public:
    explicit TextureUsageDialog(MainWindow& window);
    void refresh();

protected:
    void showEvent(QShowEvent* event) override;

private:
    MainWindow& win_;
    QTableWidget* table_ = nullptr;
    QListWidget* unused_ = nullptr;
    QLabel* unusedTitle_ = nullptr;
    QLineEdit *from_ = nullptr, *to_ = nullptr;
    QCheckBox* selectionOnly_ = nullptr;
};

} // namespace native::ui
