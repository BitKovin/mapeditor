// ui/main_window_layouts -- named layout presets and "Reset layout" (PG.14; shell/src/ui/app.ts layoutPresets): a preset is the number of viewports and
// the arrangement of the docks, kept in the settings ("layout/presets"). Thread: UI thread.
#include <QSettings>
#include <QStatusBar>

#include <DockManager.h>

#include <nlohmann/json.hpp>

#include "ui/main_window.h"

namespace native::ui {

namespace {

const char* const kPresets = "layout/presets";
constexpr int kDockVersion = 1;   // of the preset's own dock state

nlohmann::json readPresets(const QSettings* st) {
    if (!st) return nlohmann::json::object();
    nlohmann::json j = nlohmann::json::parse(st->value(kPresets).toString().toStdString(), nullptr, false);
    return j.is_object() ? j : nlohmann::json::object();
}

void writePresets(QSettings* st, const nlohmann::json& j) {
    st->setValue(kPresets, QString::fromStdString(j.dump()));
    st->sync();
}

} // namespace

std::vector<std::string> MainWindow::layoutPresets() const {
    std::vector<std::string> names;
    const nlohmann::json presets = readPresets(services_.settings);
    for (const auto& item : presets.items()) names.push_back(item.key());
    return names;
}

bool MainWindow::saveLayoutPreset(const std::string& name) {
    if (!services_.settings || name.empty()) return false;
    if (maximised_ >= 0) toggleMaximizeViewport(static_cast<size_t>(maximised_));   // every viewport belongs to the arrangement
    nlohmann::json presets = readPresets(services_.settings);
    presets[name] = {{"viewports", static_cast<int>(preset_)}, {"dock", dockManager_->saveState(kDockVersion).toBase64().toStdString()}};
    writePresets(services_.settings, presets);
    statusBar()->showMessage(QStringLiteral("Layout preset \"%1\" saved").arg(QString::fromStdString(name)), 4000);
    return true;
}

bool MainWindow::applyLayoutPreset(const std::string& name) {
    const nlohmann::json presets = readPresets(services_.settings);
    const auto it = presets.find(name);
    if (it == presets.end() || !it->is_object()) {
        statusBar()->showMessage(QStringLiteral("No layout preset \"%1\"").arg(QString::fromStdString(name)), 4000);
        return false;
    }
    if (maximised_ >= 0) toggleMaximizeViewport(static_cast<size_t>(maximised_));
    const int n = it->value("viewports", 1);
    setLayoutPreset(n == 4 ? LayoutPreset::Four : (n == 2 ? LayoutPreset::Two : LayoutPreset::One));
    const QByteArray state = QByteArray::fromBase64(QByteArray::fromStdString(it->value("dock", std::string())));
    const bool ok = !state.isEmpty() && dockManager_->restoreState(state, kDockVersion);
    hideViewportTitleBars();
    scheduleSave();
    statusBar()->showMessage((ok ? QStringLiteral("Layout preset \"%1\"") : QStringLiteral("Layout preset \"%1\" could not be restored")).arg(QString::fromStdString(name)), 4000);
    return ok;
}

bool MainWindow::deleteLayoutPreset(const std::string& name) {
    if (!services_.settings) return false;
    nlohmann::json presets = readPresets(services_.settings);
    if (!presets.erase(name)) return false;
    writePresets(services_.settings, presets);
    statusBar()->showMessage(QStringLiteral("Layout preset \"%1\" deleted").arg(QString::fromStdString(name)), 4000);
    return true;
}

void MainWindow::resetLayout() {
    if (services_.settings) services_.settings->setValue("graph/docked", false);
    if (!canLayout()) return;
    rebuildLayout(preset_);
    statusBar()->showMessage(QStringLiteral("Layout reset to the default arrangement"), 4000);
}

} // namespace native::ui
