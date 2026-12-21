// ui/main_window_autosave -- MainWindow: autosave and recovery (DX.9). Every few minutes, before Play / Export and when the window closes, a map with unsaved
// changes is written to <settings folder>/autosave/ (off the UI thread: the version is immutable). Opening a map whose autosave is newer offers it back.
#include <QDateTime>
#include <QSettings>
#include <QStatusBar>

#include <cstdio>
#include <filesystem>

#include "base/hash.h"
#include "base/log.h"
#include "doc/io.h"
#include "ui/main_window.h"
#include "ui/notifications.h"

namespace native::ui {

namespace fs = std::filesystem;

namespace {
constexpr int kDefaultMinutes = 3;
}

// <name>-<hash of the whole path>.autosave.json: two maps of one name in different folders keep their own.
std::filesystem::path MainWindow::autosaveFileFor(const std::string& relative) const {
    if (services_.autosaveDir.empty()) return {};
    std::string name = "untitled";
    if (!relative.empty()) {
        name = fs::path(relative).filename().generic_string();
        if (const size_t dot = name.find('.'); dot != std::string::npos) name.resize(dot);
        char hash[20];
        std::snprintf(hash, sizeof hash, "-%08x", static_cast<unsigned>(base::hashString(assetsRoot_ + "/" + relative) & 0xffffffffu));
        name += hash;
    }
    return fs::path(services_.autosaveDir) / (name + ".autosave.json");
}

void MainWindow::setupAutosave() {
    if (services_.autosaveDir.empty()) return;
    const int minutes = services_.settings ? services_.settings->value("autosave/minutes", kDefaultMinutes).toInt() : kDefaultMinutes;
    if (minutes <= 0) return;
    autosaveTimer_.setInterval(minutes * 60 * 1000);
    QObject::connect(&autosaveTimer_, &QTimer::timeout, this, [this] { autosaveNow(); });
    autosaveTimer_.start();
}

bool MainWindow::autosaveNow(bool wait) {
    if (!document_ || !isDirty() || document_->version == autosavedVersion_) return false;
    const fs::path file = autosaveFileFor(document_->path);
    if (file.empty()) return false;
    if (recoveryOffered_.count(file)) return false;   // an offered recovery is not overwritten before it is answered
    const std::shared_ptr<const doc::DocumentVersion> snapshot = document_;
    autosavedVersion_ = snapshot->version;
    const auto error = std::make_shared<std::string>();
    const auto work = [snapshot, file, error] { *error = doc::saveDocumentFile(*snapshot, file); };
    const auto done = [this, error] {
        if (error->empty()) return;
        autosavedVersion_ = 0;
        base::logError("autosave: " + *error);
        toast(QString::fromStdString("Autosave failed: " + *error), true);
    };
    if (wait) {
        work();
        done();
    } else {
        runBackground(work, done);
    }
    return true;
}

void MainWindow::removeAutosave(const std::string& relative) {
    const fs::path file = autosaveFileFor(relative);
    std::error_code ec;
    if (!file.empty()) fs::remove(file, ec);
    autosavedVersion_ = 0;
}

bool MainWindow::offerRecovery(const std::string& relative, const std::string& absolute) {
    const fs::path file = autosaveFileFor(relative);
    std::error_code ec;
    if (file.empty() || !fs::is_regular_file(file, ec)) return false;
    const auto saved = fs::last_write_time(file, ec);
    if (ec) return false;
    if (!absolute.empty()) {
        const auto map = fs::last_write_time(fs::path(absolute), ec);
        if (!ec && map >= saved) return false;   // the map was saved after the autosave
    }
    const QString name = relative.empty() ? QStringLiteral("an unsaved map") : QString::fromStdString(fs::path(relative).filename().generic_string());
    recoveryOffered_.insert(file);
    toastChoice(QStringLiteral("There is an autosave of %1 with changes that were not saved").arg(name), {QStringLiteral("Recover"), QStringLiteral("Discard")},
                [this, relative, file](int choice) {
                    recoveryOffered_.erase(file);
                    if (choice == 0) recoverAutosave(relative);
                    else removeAutosave(relative);
                });
    return true;
}

bool MainWindow::recoverAutosave(const std::string& relative) {
    const fs::path file = autosaveFileFor(relative);
    if (file.empty()) return false;
    if (isDirty() && !confirm(QStringLiteral("Recover autosave"), QStringLiteral("The map has unsaved changes. Replace them with the autosave?"))) return false;
    const doc::LoadResult r = doc::loadDocumentFile(file, relative);
    if (!r.version) {
        reportError(QString::fromStdString("Recover: " + r.error));
        return false;
    }
    setDocument(r.version, false);   // unsaved: Save writes it over the map
    autosavedVersion_ = r.version->version;
    statusBar()->showMessage(QStringLiteral("Recovered from the autosave: save to keep it"), 8000);
    return true;
}

} // namespace native::ui
