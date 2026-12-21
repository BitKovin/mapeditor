// ui/links_dialog -- "Entity links": what the selected entity targets and what targets it; a double click selects that entity and frames it.
// Not modal: it follows the selection and the document.
// Thread: UI thread only.
#pragma once

#include <QDialog>

class QLabel;
class QListWidget;

namespace native::ui {

class MainWindow;

class LinksDialog : public QDialog {
    Q_OBJECT
public:
    explicit LinksDialog(MainWindow& window);
    void refresh();

protected:
    void showEvent(QShowEvent* event) override;

private:
    MainWindow& win_;
    QLabel* of_ = nullptr;
    QListWidget *out_ = nullptr, *in_ = nullptr;
};

} // namespace native::ui
