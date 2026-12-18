// ui/main_window_graphs -- the Graph Picker window's side of the work (DX.8b): assigning a graph to a keyvalue, creating,
// duplicating and renaming graph files of the game folder, and the modal chooseGraph loop the Details graph row runs.
// Thread: UI thread only.
// Spec: 15_DEVELOPER_EXPERIENCE.md §4.3 (DX.8b).
#include <DockWidget.h>

#include <QInputDialog>
#include <QStatusBar>

#include "graph/graph_catalog.h"
#include "graph/graph_panel.h"
#include "tools/entity_edit.h"
#include "ui/graph_picker.h"
#include "ui/main_window.h"

namespace native::ui {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

// The keyvalues of the entity `id` (null when there is no such entity).
const std::unordered_map<std::string, std::string>* keyvaluesOf(const std::shared_ptr<const doc::DocumentVersion>& doc,
                                                                const std::string& id) {
    if (!doc) return nullptr;
    for (const auto& e : doc->entities)
        if (e->typed.id == id) return &e->typed.keyvalues;
    return nullptr;
}

} // namespace

bool MainWindow::useGraph(const std::string& entityId, const std::string& key, const std::string& rel) {
    tools::EditResult r = tools::setKeyvalue(document(), entityId, key, rel);
    r.label = "Set graph";
    if (!applyEdit(r)) return false;
    statusBar()->showMessage(qs("Graph: " + rel), 3000);
    return true;
}

std::optional<std::string> MainWindow::newGraphFor(const std::string& entityId, const std::string& key, const std::string& name) {
    if (assetsRoot_.empty()) {
        statusBar()->showMessage(QStringLiteral("Open a game folder first"), 5000);
        return std::nullopt;
    }
    if (!graphPanel_ || !graphDock_) {
        statusBar()->showMessage(QStringLiteral("The graph editor is not available"), 5000);
        return std::nullopt;
    }
    std::string graphName = name;
    if (graphName.empty()) {
        std::string targetname;
        if (const auto* kv = keyvaluesOf(document(), entityId)) {
            const auto it = kv->find("targetname");
            if (it != kv->end()) targetname = it->second;
        }
        graphName = graph::defaultGraphName(targetname, document() ? document()->path : std::string());
    }
    const std::string rel = graph::uniqueGraphPath(assetsRoot_, "scripts", graphName);
    if (graphPanel_->dirty()) {
        if (graphPanel_->filePath().isEmpty()) {   // unsaved and without a file: it would be lost
            statusBar()->showMessage(QStringLiteral("Save the open graph first"), 5000);
            return std::nullopt;
        }
        QString err;
        if (!graphPanel_->saveFile(graphPanel_->filePath(), &err)) {
            if (!err.isEmpty()) statusBar()->showMessage(err, 6000);
            return std::nullopt;
        }
    }
    const std::filesystem::path full = std::filesystem::path(assetsRoot_) / QString::fromStdString(rel).toStdString();
    std::error_code ec;
    std::filesystem::create_directories(full.parent_path(), ec);
    graphPanel_->newGraph();
    QString err;
    if (!graphPanel_->saveFile(QString::fromStdString(full.string()), &err)) {
        if (!err.isEmpty()) statusBar()->showMessage(err, 6000);
        return std::nullopt;
    }
    tools::EditResult r = tools::setKeyvalue(document(), entityId, key, rel);
    r.label = "New graph";
    if (!applyEdit(r)) return std::nullopt;
    graphDock_->toggleView(true);   // the panel already holds the new graph
    return rel;
}

std::optional<std::string> MainWindow::duplicateGraph(const std::string& rel) {
    if (assetsRoot_.empty()) {
        statusBar()->showMessage(QStringLiteral("Open a game folder first"), 5000);
        return std::nullopt;
    }
    const std::filesystem::path p(QString::fromStdString(rel).toStdString());
    const std::string folder = p.parent_path().generic_string();
    const std::string stem = p.filename().string().substr(0, p.filename().string().find('.'));
    const std::string to = graph::uniqueGraphPath(assetsRoot_, folder, stem + "_copy");
    std::string err;
    if (!graph::duplicateGraphFile(assetsRoot_, rel, to, &err)) {
        statusBar()->showMessage(qs(err), 6000);
        return std::nullopt;
    }
    statusBar()->showMessage(qs("Duplicated to " + to), 5000);
    return to;
}

bool MainWindow::renameGraph(const std::string& rel, const std::string& newName) {
    if (assetsRoot_.empty()) {
        statusBar()->showMessage(QStringLiteral("Open a game folder first"), 5000);
        return false;
    }
    const std::filesystem::path p(QString::fromStdString(rel).toStdString());
    const std::string folder = p.parent_path().generic_string();
    const std::string to = graph::uniqueGraphPath(assetsRoot_, folder, graph::graphFileName(newName));
    // Whether the graph editor has this file open, decided before the rename (afterwards the old path no longer exists); its unsaved
    // edits are saved first so reopening it from the new path loses nothing.
    const std::filesystem::path oldFull = std::filesystem::path(assetsRoot_) / QString::fromStdString(rel).toStdString();
    bool wasOpen = false;
    if (graphPanel_ && !graphPanel_->filePath().isEmpty()) {
        std::error_code ec;
        wasOpen = std::filesystem::equivalent(std::filesystem::path(graphPanel_->filePath().toStdString()), oldFull, ec);
    }
    if (wasOpen && graphPanel_->dirty()) {
        QString serr;
        if (!graphPanel_->saveFile(graphPanel_->filePath(), &serr)) {
            statusBar()->showMessage(serr.isEmpty() ? QStringLiteral("Could not save the open graph before renaming it") : serr, 6000);
            return false;
        }
    }
    std::string err;
    if (!graph::renameGraphFiles(assetsRoot_, rel, to, &err)) {
        statusBar()->showMessage(qs(err), 6000);
        return false;
    }
    // Every entity whose "graph" keyvalue is the old path gets the new one, as one undo step.
    std::shared_ptr<const doc::DocumentVersion> last;
    auto base = document();
    for (const auto& e : document()->entities) {
        for (const auto& [k, v] : e->typed.keyvalues) {
            if (k != "graph" || v != rel) continue;
            tools::EditResult r = tools::setKeyvalue(base, e->typed.id, "graph", to);
            if (r.ok()) {
                base = r.version;
                last = r.version;
            }
        }
    }
    if (last) {
        tools::EditResult r;
        r.version = last;
        r.label = "Rename graph";
        applyEdit(r, false);   // the selection stays
    }
    // The graph editor follows the file when it had it open.
    if (wasOpen) {
        QString oerr;
        if (!graphPanel_->openFile(QString::fromStdString((std::filesystem::path(assetsRoot_) / QString::fromStdString(to).toStdString()).string()), &oerr) &&
            !oerr.isEmpty())
            statusBar()->showMessage(oerr, 6000);
    }
    statusBar()->showMessage(qs("Renamed to " + to + "; other maps that use " + rel + " are not changed"), 8000);
    return true;
}

void MainWindow::chooseGraph(const std::string& entityId, const std::string& key) {
    std::string classname, targetname;
    if (const auto* kv = keyvaluesOf(document(), entityId)) {
        const auto it = kv->find("targetname");
        if (it != kv->end()) targetname = it->second;
    }
    if (document())
        for (const auto& e : document()->entities)
            if (e->typed.id == entityId) classname = e->typed.classname;
    QString title = QStringLiteral("Choose a graph for ") + qs(classname);
    if (!targetname.empty()) title += QStringLiteral(" \"") + qs(targetname) + '"';

    QString selected;
    if (const auto* kv = keyvaluesOf(document(), entityId)) {
        const auto it = kv->find(key);
        if (it != kv->end()) selected = qs(it->second);
    }
    for (;;) {
        std::vector<std::string> values;   // the "graph" keyvalues of the level (the graph module does not read the document)
        if (document())
            for (const auto& e : document()->entities) {
                const auto it = e->typed.keyvalues.find("graph");
                if (it != e->typed.keyvalues.end()) values.push_back(it->second);
            }
        GraphPicker picker(QString::fromStdString(assetsRoot_), graph::graphCatalog(assetsRoot_, values), title, selected, this);
        if (picker.exec() != QDialog::Accepted) return;
        switch (picker.choice()) {
            case GraphPicker::Choice::Use:
                useGraph(entityId, key, picker.chosen().toStdString());
                return;
            case GraphPicker::Choice::Open:
                openGraph(picker.chosen().toStdString());
                return;
            case GraphPicker::Choice::New:
                newGraphFor(entityId, key);
                return;
            case GraphPicker::Choice::Duplicate: {
                const auto copy = duplicateGraph(picker.chosen().toStdString());
                if (copy) selected = qs(*copy);
                break;   // reopen the picker with the copy selected
            }
            case GraphPicker::Choice::Rename: {
                bool ok = false;
                const QString name = QInputDialog::getText(this, QStringLiteral("Rename graph"), QStringLiteral("New name:"),
                                                           QLineEdit::Normal, QString::fromStdString(graph::graphFileName(std::filesystem::path(picker.chosen().toStdString()).filename().string().substr(0, std::filesystem::path(picker.chosen().toStdString()).filename().string().find('.')))), &ok);
                if (ok && !name.trimmed().isEmpty()) renameGraph(picker.chosen().toStdString(), name.toStdString());
                break;   // reopen the picker
            }
            case GraphPicker::Choice::None:
                return;
        }
    }
}

} // namespace native::ui
