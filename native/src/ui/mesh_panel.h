// ui/mesh_panel -- the Mesh dock (DX.19b): every mesh operation as a button with its key chip from the keymap, greyed out when the action cannot run
// here, built from the action registry (mesh_panel_model). The window opens the dock when mesh mode starts.
//
// Owns: the MeshPanel widget (the scroll area, the group titles, the op buttons and their key chips, the "enter mesh mode" hint) and the refresh
// wiring: the rows are rebuilt when the keymap changes, the enabled states follow the selection and the tool line (deferred, like ToolOptionsPanel).
// Thread: UI thread only.
// Spec: 15_DEVELOPER_EXPERIENCE.md §5.4 (DX.19b).
#pragma once

#include <QTimer>
#include <QWidget>

#include <vector>

#include "ui/mesh_panel_model.h"

class QLabel;
class QPushButton;
class QVBoxLayout;

namespace native::ui {

class MainWindow;

class MeshPanel : public QWidget {
    Q_OBJECT
public:
    explicit MeshPanel(MainWindow& window, QWidget* parent = nullptr);

    /// Rebuilds the rows and the enabled states now (they follow by themselves, a turn of the event loop after a change).
    void refreshNow();
    /// A button, key chip or the hint by object name ("op:mesh.flip", "op:mesh.element:2", "keys:mesh.extrude", "hint").
    QWidget* part(const QString& objectName) const;

private:
    void rebuild();
    void refreshEnabled();
    void runOp(const MeshOp& op);

    MainWindow& win_;
    QVBoxLayout* layout_ = nullptr;
    QWidget* body_ = nullptr;   // the container the group titles and rows live in (rebuilt)
    QLabel* hint_ = nullptr;
    QTimer* timer_ = nullptr;
    struct Row {
        MeshOp op;
        QPushButton* button = nullptr;
        QLabel* chip = nullptr;
    };
    std::vector<Row> rows_;
};

} // namespace native::ui
