// ui/main_window_document -- the document side of the main window: opening, saving, recent files, the assets root, the title.
//
// Loads and saves run on the job pool (the UI thread only snapshots the version pointer and shows the result); without a pool they
// run inline, which keeps tests simple. A finished job hands its result to the UI thread through a queue drained by a timer.
// Spec: 03_DOCUMENT.md §3, 08_MILESTONES.md T2.2.
#include <QApplication>
#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QStringList>

#include <algorithm>
#include <filesystem>
#include <set>

#include <core/entdef.h>
#include <core/profile.h>
#include <core/textures.h>
#include <core/texplan.h>

#include "base/jobs.h"
#include "base/hash.h"
#include "base/log.h"
#include "doc/commands.h"
#include "doc/document.h"
#include "doc/changeset.h"
#include "core/document.h"
#include "doc/io.h"
#include "doc/prefabs.h"
#include "tools/door_angles.h"
#include "render/picking.h"
#include "render/render_thread.h"
#include "render/viewport_window.h"
#include "light/light_link.h"
#include "light/lighting_service.h"
#include "gpu/device.h"
#include "scene/builder.h"
#include "scene/model_entity.h"
#include "scene/model_store.h"
#include "scene/point_box.h"
#include "ui/asset_picker.h"
#include "ui/main_window.h"
#include "ui/messages_panel.h"
#include "ui/registry_menus.h"

namespace fs = std::filesystem;

namespace native::ui {

namespace {
constexpr size_t kMaxRecent = 10;

std::string generic(const fs::path& p) { return p.generic_string(); }
} // namespace

bool MainWindow::isDirty() const { return document_ && document_->version != savedVersion_; }

void MainWindow::updateTitle() {
    QString title = QString::fromLatin1(windowTitle());
    if (document_) {
        const QString name = document_->path.empty() ? QStringLiteral("untitled") : QString::fromStdString(document_->path);
        title = name + (isDirty() ? QStringLiteral(" *") : QString()) + QStringLiteral(" - ") + title;
    }
    setWindowTitle(title);
}

void MainWindow::reportError(const QString& message) {
    base::logError(message.toStdString());
    statusBar()->showMessage(message, 8000);
    if (errorHandler_) errorHandler_(message);
    else QMessageBox::critical(this, QString::fromLatin1(windowTitle()), message);
}

void MainWindow::onDeviceLost(const QString& why) {
    if (deviceLostShown_) return;
    deviceLostShown_ = true;
    refreshStats();
    const QString text = QStringLiteral("The graphics driver reported an error and the GPU device was lost (%1).\n\n"
                                        "The viewports have stopped drawing and lighting has stopped. The map is still open: save it, then restart the editor.").arg(why);
    base::logError(text.toStdString());
    statusBar()->showMessage(QStringLiteral("GPU device lost - save the map and restart the editor"), 0);
    if (errorHandler_) {
        errorHandler_(text);
        return;
    }
    QMessageBox box(QMessageBox::Critical, QString::fromLatin1(windowTitle()), text, QMessageBox::Close, this);
    QPushButton* save = box.addButton(QStringLiteral("Save map"), QMessageBox::AcceptRole);
    save->setEnabled(document_ != nullptr);
    box.exec();
    if (box.clickedButton() == save) saveDocument();
}

void MainWindow::setAssetsRoot(const std::string& folder) {
    assetsRoot_ = folder.empty() ? folder : generic(fs::path(folder).lexically_normal());
    if (services_.settings) services_.settings->setValue("assets/root", QString::fromStdString(assetsRoot_));
    if (prefabLib_) {
        prefabLib_->setAssetsRoot(assetsRoot_);
        updatePrefabs();
    }
    setupScene();
    emit assetsRootChanged();
}

MainWindow::ResolvedPath MainWindow::resolveAssetPath(const std::string& path) const {
    ResolvedPath out;
    if (assetsRoot_.empty()) {
        out.error = "Choose the assets folder first (File > Assets folder...).";
        return out;
    }
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(fs::path(assetsRoot_), ec);
    fs::path p(path);
    if (p.is_relative()) p = root / p;
    const fs::path full = fs::weakly_canonical(p, ec);
    const fs::path rel = full.lexically_relative(root);
    if (rel.empty() || *rel.begin() == ".." || rel.is_absolute()) {
        out.error = "\"" + path + "\" is not inside the assets folder " + assetsRoot_;
        return out;
    }
    out.relative = generic(rel);
    out.absolute = full.string();
    return out;
}

void MainWindow::addRecent(const std::string& absolutePath) {
    const std::string key = generic(fs::path(absolutePath));
    recent_.erase(std::remove(recent_.begin(), recent_.end(), key), recent_.end());
    recent_.insert(recent_.begin(), key);
    if (recent_.size() > kMaxRecent) recent_.resize(kMaxRecent);
    if (services_.settings) {
        QStringList list;
        for (const std::string& r : recent_) list << QString::fromStdString(r);
        services_.settings->setValue("files/recent", list);
    }
}

// ---- threading -----------------------------------------------------------------------------------------------------------------

void MainWindow::runJob(std::function<void()> work, std::function<void()> done) {
    ++pendingJobs_;
    if (menus()) menus()->refresh();
    refreshCursorUnderPointer();   // DX.1: the busy cursor while a job runs
    if (!services_.jobs) {
        work();
        --pendingJobs_;
        done();
        refreshCursorUnderPointer();
        return;
    }
    std::shared_ptr<Completed> completed = completed_;
    services_.jobs->submit(
        [work = std::move(work), done = std::move(done), completed]() mutable {
            work();
            std::lock_guard<std::mutex> lock(completed->mutex);
            completed->queue.emplace_back(true, std::move(done));
        },
        /*priority*/ 5);
    completedTimer_.start();
    refreshCursorUnderPointer();
}

void MainWindow::runBackground(std::function<void()> work, std::function<void()> done) {
    if (!services_.jobs) {
        work();
        done();
        return;
    }
    ++backgroundJobs_;
    std::shared_ptr<Completed> completed = completed_;
    services_.jobs->submit(
        [work = std::move(work), done = std::move(done), completed]() mutable {
            work();
            std::lock_guard<std::mutex> lock(completed->mutex);
            completed->queue.emplace_back(false, std::move(done));
        },
        /*priority*/ 3);
    completedTimer_.start();
}

void MainWindow::drainCompleted() {
    for (;;) {
        std::function<void()> next;
        bool counts = true;
        {
            std::lock_guard<std::mutex> lock(completed_->mutex);
            if (completed_->queue.empty()) break;
            counts = completed_->queue.front().first;
            next = std::move(completed_->queue.front().second);
            completed_->queue.pop_front();
        }
        if (counts) --pendingJobs_;
        else --backgroundJobs_;
        next();
    }
    if (pendingJobs_ <= 0) pendingJobs_ = 0;
    if (backgroundJobs_ <= 0) backgroundJobs_ = 0;
    if (pendingJobs_ == 0 && backgroundJobs_ == 0) completedTimer_.stop();
    refreshCursorUnderPointer();   // DX.1: the busy cursor when the job count changed
}

// ---- document ------------------------------------------------------------------------------------------------------------------

void MainWindow::setDocument(std::shared_ptr<const doc::DocumentVersion> version, bool saved) {
    scaleFigure_.reset();
    tempPivot_.reset();
    if (saved && version) savedVersion_ = version->version;
    uvEndDrag(false);
    if (uv_) uv_ = UvState{};   // the faces belonged to the old document
    history_->reset(std::move(version));   // the listener makes it current, updates the title and menus and tells the panels
    selectionHistory_.clear();
    selectionHistory_.record(selection_->items());
}

bool MainWindow::commitEdit(const std::string& label, std::shared_ptr<const doc::DocumentVersion> after) {
    return history_->commit({label, document_, std::move(after)});
}

bool MainWindow::canUndo() const { return history_->canUndo(); }
bool MainWindow::canRedo() const { return history_->canRedo(); }

std::string MainWindow::undoText() const { return history_->canUndo() ? "Undo " + history_->undoLabel() : "Undo"; }
std::string MainWindow::redoText() const { return history_->canRedo() ? "Redo " + history_->redoLabel() : "Redo"; }

void MainWindow::undo() {
    const std::string label = history_->undoLabel();
    if (history_->undo()) statusBar()->showMessage(QStringLiteral("Undo %1").arg(QString::fromStdString(label)), 4000);
}

void MainWindow::redo() {
    const std::string label = history_->redoLabel();
    if (history_->redo()) statusBar()->showMessage(QStringLiteral("Redo %1").arg(QString::fromStdString(label)), 4000);
}

void MainWindow::openDocument(const std::string& path) {
    if (busy()) {
        statusBar()->showMessage(QStringLiteral("Busy: wait for the current load or save to finish"), 4000);
        return;
    }
    const ResolvedPath rp = resolveAssetPath(path);
    if (!rp.error.empty()) {
        reportError(QString::fromStdString(rp.error));
        return;
    }
    const uint64_t serial = ++openSerial_;
    statusBar()->showMessage(QStringLiteral("Loading %1 ...").arg(QString::fromStdString(rp.relative)));
    auto result = std::make_shared<doc::LoadResult>();
    const std::string relative = rp.relative, absolute = rp.absolute;
    runJob([result, relative, absolute] { *result = doc::loadDocumentFile(fs::path(absolute), relative); },
           [this, serial, relative, absolute, result] {
               if (result->version) addRecent(absolute);
               finishOpen(serial, relative, *result);
           });
}

void MainWindow::finishOpen(uint64_t serial, const std::string& relative, const doc::LoadResult& result) {
    if (serial != openSerial_) return;   // a newer open replaced this one
    if (!result.version) {
        reportError(QString::fromStdString(result.error));
        return;
    }
    autosaveNow(true);   // opening over unsaved changes keeps them in the autosave
    setDocument(result.version, true);
    const doc::LoadTimings& t = result.timings;
    const QString msg = QStringLiteral("Loaded %1: %2 entities, %3 brushes in %4 ms (read %5, parse %6, nodes %7, validate %8)")
                            .arg(QString::fromStdString(relative))
                            .arg(result.version->entities.size())
                            .arg(result.brushes)
                            .arg(t.totalMs, 0, 'f', 0)
                            .arg(t.readMs, 0, 'f', 0)
                            .arg(t.parseMs, 0, 'f', 0)
                            .arg(t.nodesMs, 0, 'f', 0)
                            .arg(t.validateMs, 0, 'f', 0);
    // DX.16d: doors whose angles were the engine's turn are offered the one-time conversion (no dialog, nothing changes by itself).
    QString status = msg;
    if (entityDefs_) {
        const std::vector<std::string> doors = tools::doorsWithAngleTurns(*result.version, entityDefs_.get());
        if (!doors.empty())
            status += QStringLiteral("  ·  %1 door(s) use angles as their turn: Edit ▸ Convert door angles to rotationOffset")
                .arg(static_cast<qulonglong>(doors.size()));
    }
    base::logInfo(msg.toStdString());
    statusBar()->showMessage(status, 10000);
    offerRecovery(relative, resolveAssetPath(relative).absolute);
}

void MainWindow::saveDocument() {
    if (!document_ || busy()) return;
    if (document_->path.empty()) {
        saveAsWithDialog();
        return;
    }
    const ResolvedPath rp = resolveAssetPath(document_->path);
    if (!rp.error.empty()) {
        reportError(QString::fromStdString(rp.error));
        return;
    }
    saveTo(rp.relative, rp.absolute);
}

void MainWindow::saveDocumentAs(const std::string& path) {
    if (!document_ || busy()) return;
    const ResolvedPath rp = resolveAssetPath(path);
    if (!rp.error.empty()) {
        reportError(QString::fromStdString(rp.error));
        return;
    }
    saveTo(rp.relative, rp.absolute);
}

void MainWindow::saveTo(const std::string& relative, const std::string& absolute) {
    // The UI thread only snapshots the version pointer; the worker serialises and writes it.
    const std::shared_ptr<const doc::DocumentVersion> snapshot = document_;
    statusBar()->showMessage(QStringLiteral("Saving %1 ...").arg(QString::fromStdString(relative)));
    auto error = std::make_shared<std::string>();
    runJob([snapshot, absolute, error] {
               // the file as it was stays beside it (<name>.bak), as Radiant does; a failed copy does not stop the save
               std::error_code ec;
               if (fs::is_regular_file(fs::path(absolute), ec)) fs::copy_file(fs::path(absolute), fs::path(absolute + ".bak"), fs::copy_options::overwrite_existing, ec);
               *error = doc::saveDocumentFile(*snapshot, fs::path(absolute));
           },
           [this, snapshot, relative, absolute, error] {
               if (!error->empty()) {
                   reportError(QString::fromStdString(*error));
                   return;
               }
               addRecent(absolute);
               removeAutosave(relative);   // what was unsaved is in the file now
               if (snapshot->path != relative) removeAutosave(snapshot->path);   // Save As: nor under the old name
               if (document_ && document_->path != relative) {
                   // Save As: the document takes the new path (a new version over the same nodes).
                   auto renamed = std::make_shared<doc::DocumentVersion>(*document_);
                   renamed->path = relative;
                   renamed->version = doc::nextVersionNumber();
                   const bool wasSnapshot = document_ == snapshot;
                   if (wasSnapshot) savedVersion_ = renamed->version;
                   history_->reset(renamed);   // versions carry their path: the undo steps of the old path end here
               } else if (document_ == snapshot) {
                   savedVersion_ = snapshot->version;
               }
               updateTitle();
               if (menus()) menus()->refresh();
               emit documentChanged();
               statusBar()->showMessage(QStringLiteral("Saved %1").arg(QString::fromStdString(relative)), 6000);
           });
}

// ---- prefabs -------------------------------------------------------------------------------------------------------------------

// One expansion at a time: while a job runs, later versions only set expandAgain_ (a gizmo drag commits a version per mouse move). The
// done callback applies the result when it is for the current version, or when the instances are the same ones in the same order (one
// moved or edited, none added or removed - the expansion of an older version is still about the right objects), then starts another
// expansion when the document moved on, so the newest version wins without queueing a job per version.
void MainWindow::updatePrefabs() {
    if (!document_) {
        expandAgain_ = false;
        if (expansion_) {
            expansion_.reset();
            emit prefabExpansionChanged();
        }
        return;
    }
    if (document_->instances.empty() && (!expansion_ || expansion_->instances.empty())) {
        expandAgain_ = false;
        if (!expansion_ || expansion_->documentVersion != document_->version) {
            auto empty = std::make_shared<doc::Expansion>();
            empty->documentVersion = document_->version;
            expansion_ = empty;
            emit prefabExpansionChanged();
        }
        return;
    }
    if (expandRunning_) {
        expandAgain_ = true;   // the running job re-checks and starts another expansion when it is done
        return;
    }
    expandRunning_ = true;
    ++expandsStarted_;
    const auto version = document_;
    const auto resolver = prefabResolver_;
    const auto library = prefabLib_;
    auto result = std::make_shared<std::shared_ptr<const doc::Expansion>>();
    runBackground([version, resolver, library, result] { *result = resolver->expand(*version); },
                  [this, version, result] {
                      expandRunning_ = false;
                      if (!document_) return;   // the document closed while the job ran: the null expansion stays
                      const bool current = version == document_;
                      bool sameIds = false;
                      if (!current) {   // an instance moved or edited (same ids, same order): the result is still about the right objects
                          std::vector<std::string> currentIds;
                          for (const auto& n : document_->instances) currentIds.push_back(n->typed.id);
                          sameIds = doc::instanceIds(**result) == currentIds;
                      }
                      if (!current && !sameIds) {
                          if (expandAgain_) {
                              expandAgain_ = false;
                              updatePrefabs();   // for the newest version
                          }
                          return;
                      }
                      expansionChanged_ = doc::changedInstances(expansion_.get(), **result);
                      expansion_ = *result;
                      emit prefabExpansionChanged();
                      // Problems go to the log, not the status bar: they would hide the "Loaded ..." message of the open that caused them.
                      for (const std::string& problem : expansion_->problems()) base::logWarning("prefab " + problem);
                      if (expandAgain_ || !current) {
                          expandAgain_ = false;
                          updatePrefabs();   // the document moved on: expand the newest version
                      }
                  });
}

void MainWindow::pollPrefabs() {
    if (!document_ || prefabPolling_ || prefabLib_->empty()) return;
    prefabPolling_ = true;
    const auto version = document_;
    const auto resolver = prefabResolver_;
    const auto library = prefabLib_;
    struct Found {
        std::vector<std::string> changed;
        std::shared_ptr<const doc::Expansion> expansion;
    };
    auto found = std::make_shared<Found>();
    runBackground(
        [version, resolver, library, found] {
            found->changed = library->refresh();
            if (!found->changed.empty()) found->expansion = resolver->expand(*version);
        },
        [this, version, found] {
            prefabPolling_ = false;
            if (found->changed.empty()) return;
            if (document_ != version) {   // the document moved on meanwhile: its own expansion picks the reloaded files up
                updatePrefabs();
                return;
            }
            // Instances that read a changed file, before and after (a file can start or stop being needed when an include changed).
            std::set<std::string> ids;
            if (expansion_)
                for (const std::string& id : expansion_->instancesUsing(found->changed)) ids.insert(id);
            for (const std::string& id : found->expansion->instancesUsing(found->changed)) ids.insert(id);
            doc::ChangeSet cs;
            cs.fromVersion = cs.toVersion = version->version;
            for (const std::string& id : ids) {
                doc::ChangedEntity ce;
                ce.instance = id;
                ce.kinds = doc::Prefab;
                for (const auto& n : version->instances)
                    if (n->typed.id == id) {
                        ce.before.add(n->typed.origin);
                        ce.after.add(n->typed.origin);
                    }
                cs.entities.push_back(std::move(ce));
            }
            expansionChanged_ = doc::changedInstances(expansion_.get(), *found->expansion);
            expansion_ = found->expansion;
            emit prefabExpansionChanged();
            emit prefabsChanged(cs);
            const std::vector<std::string> problems = expansion_->problems();
            statusBar()->showMessage(
                problems.empty() ? QStringLiteral("Prefab %1 changed on disk: %2 instance(s) updated")
                                       .arg(QString::fromStdString(found->changed.front()))
                                       .arg(static_cast<int>(ids.size()))
                                 : QString::fromStdString("Prefabs: " + problems.front()),
                8000);
        });
}

// ---- dialogs -------------------------------------------------------------------------------------------------------------------

void MainWindow::chooseAssetsRootWithDialog() {
    const QString start = assetsRoot_.empty() ? QDir::homePath() : QString::fromStdString(assetsRoot_);
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Assets folder"), start);
    if (!dir.isEmpty()) setAssetsRoot(dir.toStdString());
}

bool MainWindow::newDocument() {
    if (busy()) return false;
    if (isDirty()) {
        if (!confirm(QStringLiteral("New map"), QStringLiteral("The map has unsaved changes. Discard them?"))) return false;
        removeAutosave(document_->path);   // discarded on purpose
    }
    const std::string text = std::string("{\"entities\": [], \"prefabInstances\": [], \"schemaVersion\": \"") + core::kSchemaVersion + "\"}";
    const doc::LoadResult r = doc::loadDocumentText(text);
    if (!r.version) {
        reportError(QString::fromStdString(r.error));
        return false;
    }
    setDocument(r.version, true);   // nothing to lose yet; the missing path makes Save ask where to put it
    statusBar()->showMessage(QStringLiteral("New map"), 3000);
    return true;
}

// ---- what the dialogs remember, per game folder (DX.12) ------------------------------------------------------------------------

namespace {
QString memoryKey(const std::string& assetsRoot, const char* what) {
    return QStringLiteral("memory/%1/%2").arg(static_cast<quint32>(base::hashString(assetsRoot)), 8, 16, QLatin1Char('0')).arg(QLatin1String(what));
}
} // namespace

QString MainWindow::lastFolder(const char* kind, const QString& fallback) const {
    if (!services_.settings) return fallback;
    const QString dir = services_.settings->value(memoryKey(assetsRoot_, kind)).toString();
    return !dir.isEmpty() && QDir(dir).exists() ? dir : fallback;
}

void MainWindow::rememberFolder(const char* kind, const QString& file) {
    if (services_.settings && !file.isEmpty()) services_.settings->setValue(memoryKey(assetsRoot_, kind), QFileInfo(file).absolutePath());
}

void MainWindow::restorePicker(AssetPicker& picker) const {
    if (!services_.settings) return;
    const QSize size = services_.settings->value(memoryKey(assetsRoot_, "pickerSize")).toSize();
    if (size.isValid()) picker.resize(size);
    picker.setBrowseFolder(lastFolder("asset", QString::fromStdString(assetsRoot_)));
}

void MainWindow::rememberPicker(const AssetPicker& picker) {
    if (!services_.settings) return;
    services_.settings->setValue(memoryKey(assetsRoot_, "pickerSize"), picker.size());
    services_.settings->setValue(memoryKey(assetsRoot_, "asset"), picker.browseFolder());
}

void MainWindow::openWithDialog() {
    if (assetsRoot_.empty()) {
        chooseAssetsRootWithDialog();
        if (assetsRoot_.empty()) return;
    }
    const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Open map"), lastFolder("maps", QString::fromStdString(assetsRoot_ + "/maps")),
                                                      QStringLiteral("Maps (*.map.json);;All files (*)"));
    if (file.isEmpty()) return;
    rememberFolder("maps", file);
    openDocument(file.toStdString());
}

void MainWindow::saveAsWithDialog() {
    if (!document_) return;
    if (assetsRoot_.empty()) {
        chooseAssetsRootWithDialog();
        if (assetsRoot_.empty()) return;
    }
    // a map that has a file starts there; a new one starts in the folder last used
    const QString start = document_->path.empty() ? lastFolder("maps", QString::fromStdString(assetsRoot_ + "/maps")) + QStringLiteral("/untitled.map.json")
                                                  : QString::fromStdString(assetsRoot_ + "/" + document_->path);
    const QString file = QFileDialog::getSaveFileName(this, QStringLiteral("Save map as"), start,
                                                      QStringLiteral("Maps (*.map.json);;All files (*)"));
    if (file.isEmpty()) return;
    rememberFolder("maps", file);
    saveDocumentAs(file.toStdString());
}


// ---- the scene (T3.4) ----------------------------------------------------------------------------------------------------------

// The game's entity definitions of the assets root (class boxes for picking and drawing, colours, keys) and the picker's boxes. setupScene reads them once a viewport
// exists; the offscreen tests call it themselves (they have no render thread). Without an assets root, or without a readable profile, nothing changes.
void MainWindow::loadEntityDefinitions() {
    if (assetsRoot_.empty()) return;
    const fs::path root(assetsRoot_);
    std::string file;
    try {
        file = core::loadProfile(root).entityDefinitions;
    } catch (const std::exception&) {
        return;   // no profile: no definitions (setupScene reports the broken one)
    }
    entityDefs_ = std::make_shared<core::EntityDefinitions>(core::loadEntityDefinitions(root / file));
    for (const std::string& warning : entityDefs_->warnings) {   // DX.11: a broken definition is said, not guessed around
        base::logWarning(file + ": " + warning);
        if (messagesPanel_) messagesPanel_->add(QString::fromStdString(file + ": " + warning), QDateTime::currentDateTime(), false);
    }
    if (!picker_) picker_ = std::make_unique<render::Picker>();
    picker_->setBoxOf(scene::classBoxes(entityDefs_.get()));
    {   // the game's default of a key (the .ent's model_path of a class) for entities that do not set it
        const auto defs = entityDefs_;
        scene::setKeyDefaultProvider([defs](const std::string& classname, const std::string& key) -> std::string {
            const core::EntClass* c = defs ? defs->find(classname) : nullptr;
            if (!c) return {};
            for (const core::EntKey& k : c->keys)
                if (k.key == key && k.defaultValue) return *k.defaultValue;
            return {};
        });
    }
    if (prefabResolver_) prefabResolver_->setDefinitions(entityDefs_);   // DX.16c: offset keys follow the instance transforms
    updatePrefabs();
}

void MainWindow::setupScene() {
    syncHideGroups();
    if (!services_.renderThread || !services_.jobs) return;
    if (!builder_) {
        builder_ = std::make_unique<scene::SceneBuilder>(*services_.jobs);
        render::RenderThread* rt = services_.renderThread;
        builder_->setListener([this, rt](const std::shared_ptr<const scene::SceneSnapshot>& snapshot) {
            rt->setSnapshot(snapshot);
            // picking and the outline live on the UI thread
            QMetaObject::invokeMethod(this, [this, snapshot] { onSnapshot(snapshot); }, Qt::QueuedConnection);
        });
    }
    if (assetsRoot_.empty()) return;
    const fs::path root(assetsRoot_);
    core::GameProfile profile;
    try {
        profile = core::loadProfile(root);
        profileError_.clear();
    } catch (const std::exception& e) {
        // a broken game_profile.json is loud, and the previous profile stays in use (it is fixed in Settings > Game profile or by hand)
        profileError_ = e.what();
        reportError(QStringLiteral("game_profile.json: ") + QString::fromUtf8(e.what()));
        emit entityDefinitionsChanged();
        return;
    }
    profile_ = std::make_shared<const core::GameProfile>(profile);
    if (!lighting_ && !services_.rtLit && services_.device && services_.device->caps().lit()) {   // the live lighting: made once, fed by onSnapshot
        lightLink_ = std::make_shared<light::LightLink>(*services_.device);
        services_.renderThread->setLightLink(lightLink_);
        lighting_ = std::make_unique<light::LightingService>(*services_.device, *lightLink_);
        if (!lighting_->valid()) {
            lighting_.reset();
            services_.renderThread->setLightLink(nullptr);
            lightLink_.reset();
        }
    }
    rebuildTextureEnvironment();
    services_.renderThread->setTextureSource(root, services_.jobs);
    if (!modelStore_) modelStore_ = std::make_unique<scene::ModelStore>();
    {   // the models are read from the assets folder; a finished load comes back on the UI thread (the store and the window go together)
        QPointer<MainWindow> self(this);
        const auto queued = modelChangeQueued_;
        modelStore_->setSource(root, services_.jobs, [self, queued] {
            if (queued->exchange(true) || !QCoreApplication::instance()) return;   // one pending call covers every load that finishes meanwhile
            QMetaObject::invokeMethod(QCoreApplication::instance(), [self, queued] {
                queued->store(false);
                if (self) self->modelStoreChanged();
            }, Qt::QueuedConnection);
        });
        modelStore_->install();
    }
    loadEntityDefinitions();
    prefabRoot_ = profile.prefabRoot;
    refreshOverlays();
    emit entityDefinitionsChanged();
}

// A fresh texture environment (textures, their properties, texture groups are read again) for the scene builder: after the game profile or a texture's properties changed.
void MainWindow::rebuildTextureEnvironment() {
    if (!profile_ || assetsRoot_.empty()) return;
    texEnv_ = std::make_shared<core::texplan::TexEnvironment>(std::filesystem::path(assetsRoot_), *profile_);
    scene::ReliefEnv env;
    const auto e = texEnv_;
    env.info = [e](const std::string& p) { return e->info(p); };
    env.groups = [e](const std::string& n) { return e->group(n); };
    env.revision = ++reliefRevision_;
    builder_->setReliefEnv(env);
}

void MainWindow::submitScene(const doc::ChangeSet& changes) {
    if (!builder_ || !document_) return;
    builder_->submit(document_, changes, expansion_);
}

// The level's sky as the Shell picks it (model/sky.ts levelSkyTexture): `_sky_texture`, else with Auto sky on the first skybox of the assets.
void MainWindow::updateSky() {
    if (!services_.renderThread) return;
    std::string sky;
    if (document_) {
        for (const auto& e : document_->entities) {
            if (e->typed.classname != "worldspawn") continue;
            const auto& kv = e->typed.keyvalues;
            const auto t = kv.find("_sky_texture");
            if (t != kv.end() && !t->second.empty()) {
                sky = t->second;
            } else {
                const auto a = kv.find("_sky_auto");
                if (a != kv.end() && (a->second == "box" || a->second == "areas") && !assetsRoot_.empty()) {
                    const auto boxes = core::listSkyboxes(fs::path(assetsRoot_));
                    if (!boxes.empty()) sky = boxes.front();
                }
            }
            break;
        }
    }
    services_.renderThread->setSkyTexture(sky);
}

bool MainWindow::sceneReady() const {
    if (!builder_ || !services_.renderThread || !builder_->idle() || !builder_->snapshot()) return false;
    const render::RenderThread::SceneInfo info = services_.renderThread->sceneInfo();
    return info.scene.queued == 0 && info.texturesPending == 0 && info.scene.objects > 0;
}

bool MainWindow::frameScene() {
    const auto snap = builder_ ? builder_->snapshot() : nullptr;
    if (!snap) return false;
    doc::Box box;
    for (const auto& [key, p] : snap->objects)
        if (p.additive && p.bounds.valid()) box.add(p.bounds);
    if (!box.valid()) return false;
    for (const ViewportPanel& panel : panels_) {
        panel.window->rig().frame({box.mn.x, box.mn.y, box.mn.z}, {box.mx.x, box.mx.y, box.mx.z});
        panel.window->viewChanged();
    }
    return true;
}

bool MainWindow::revertToSaved() {
    if (!document_ || busy() || document_->path.empty()) {
        statusBar()->showMessage(QStringLiteral("Revert: the map has no file yet"), 4000);
        return false;
    }
    if (isDirty() && !confirm(QStringLiteral("Revert to saved"), QStringLiteral("Read \"%1\" again and drop the changes made since it was saved?").arg(QString::fromStdString(document_->path))))
        return false;
    openDocument(document_->path);
    return true;
}

} // namespace native::ui
