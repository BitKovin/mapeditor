// ui/sky_picker -- the "Choose..." dialog of the level's skybox (PG.2; shell/src/ui/levelSettingsPanel.ts chooseSky): the skyboxes of env/ with a
// picture of each (the front face, or the panorama). Tests build it but never exec() it.
// Thread: UI thread only.
#pragma once

#include <QDialog>

#include <string>
#include <vector>

class QListWidget;

namespace native::ui {

class MainWindow;

class SkyPicker : public QDialog {
    Q_OBJECT
public:
    SkyPicker(MainWindow& window, const std::vector<std::string>& textures, const QString& current, QWidget* parent = nullptr);

    QString chosen() const;   // empty = none
    std::vector<std::string> listed() const;

private:
    QListWidget* list_ = nullptr;
};

} // namespace native::ui
