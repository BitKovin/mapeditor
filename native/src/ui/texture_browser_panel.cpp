// ui/texture_browser_panel -- see texture_browser_panel.h.
#include "ui/texture_browser_panel.h"

#include <QApplication>
#include <QSignalBlocker>
#include <algorithm>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <utility>
#include <QMouseEvent>
#include <QMenu>
#include <QMetaObject>
#include <QPixmap>
#include <QPointer>
#include <QRunnable>
#include <QScrollBar>
#include <QSplitter>
#include <QStatusBar>
#include <QPainter>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "core/albedo.h"
#include "core/textures.h"
#include "doc/level_settings.h"
#include "tools/texturing/browser.h"
#include "ui/main_window.h"

namespace native::ui {

namespace {

constexpr int kThumb = 84;
constexpr int kPath = Qt::UserRole;

QString qs(const std::string& s) { return QString::fromStdString(s); }

QString skyNote(const std::string& path) {
    if (!tools::tex::isSkyTexture(path)) return {};
    return native::doc::isCubemapPath(path) ? QStringLiteral("\nSkybox: drawn by direction (env/ cubemap), no lightmap, blocks no light")
                                            : QStringLiteral("\nSky texture: no lightmap, blocks no light; the engine draws it flat (a skybox is env/<name>_cube)");
}

// The "SKY" badge of a sky texture's tile.
QImage withSkyBadge(QImage image, const std::string& path) {
    if (!tools::tex::isSkyTexture(path) || image.isNull()) return image;
    QPainter p(&image);
    QFont font = p.font();
    font.setPixelSize(11);
    font.setBold(true);
    p.setFont(font);
    const QRect box(2, 2, 30, 14);
    p.fillRect(box, QColor(20, 40, 70, 210));
    p.setPen(QColor(170, 210, 255));
    p.drawText(box, Qt::AlignCenter, QStringLiteral("SKY"));
    return image;
}

// Decodes one texture to a thumbnail on a pool thread and posts the result to the panel.
class ThumbJob : public QRunnable {
public:
    ThumbJob(QPointer<TextureBrowserPanel> panel, std::filesystem::path root, std::shared_ptr<const core::GameProfile> profile, std::string path, std::shared_ptr<std::atomic<uint64_t>> gen, uint64_t myGen)
        : panel_(std::move(panel)), root_(std::move(root)), profile_(std::move(profile)), path_(std::move(path)), gen_(std::move(gen)), myGen_(myGen) {
        setAutoDelete(true);
    }
    void run() override {
        if (gen_->load() != myGen_) return;
        int w = 0, h = 0;
        const QImage thumb = decodeThumbnail(root_, *profile_, path_, kThumb, &w, &h);
        if (gen_->load() != myGen_) return;
        QPointer<TextureBrowserPanel> panel = panel_;
        const QString path = QString::fromStdString(path_);
        QMetaObject::invokeMethod(qApp, [panel, path, thumb, w, h] {
            if (panel) panel->thumbnailReady(path, thumb, w, h);
        }, Qt::QueuedConnection);
    }

private:
    QPointer<TextureBrowserPanel> panel_;
    std::filesystem::path root_;
    std::shared_ptr<const core::GameProfile> profile_;
    std::string path_;
    std::shared_ptr<std::atomic<uint64_t>> gen_;
    uint64_t myGen_;
};

} // namespace

TextureBrowserPanel::TextureBrowserPanel(MainWindow& window, QWidget* parent) : QWidget(parent), win_(window), generation_(std::make_shared<std::atomic<uint64_t>>(1)) {
    setObjectName(QStringLiteral("textureBrowser"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(4, 4, 4, 0);
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("search"));
    search_->setPlaceholderText(QStringLiteral("Search textures"));
    search_->setClearButtonEnabled(true);
    bar->addWidget(search_, 1);
    auto* rescan = new QToolButton(this);
    rescan->setObjectName(QStringLiteral("rescan"));
    rescan->setText(QStringLiteral("\u21BB"));
    rescan->setToolTip(QStringLiteral("Rescan the texture folder"));
    QObject::connect(rescan, &QToolButton::clicked, this, [this] { win_.rescanTextures(); });
    bar->addWidget(rescan);
    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("count"));
    bar->addWidget(count_);
    v->addLayout(bar);
    auto* split = new QSplitter(Qt::Horizontal, this);
    folders_ = new QListWidget(split);
    folders_->setObjectName(QStringLiteral("folders"));
    grid_ = new QListWidget(split);
    grid_->setObjectName(QStringLiteral("grid"));
    grid_->setViewMode(QListView::IconMode);
    grid_->setIconSize(QSize(kThumb, kThumb));
    grid_->setGridSize(QSize(kThumb + 24, kThumb + 34));
    grid_->setResizeMode(QListView::Adjust);
    grid_->setMovement(QListView::Static);
    grid_->setUniformItemSizes(true);
    grid_->setWordWrap(true);
    grid_->setSelectionMode(QAbstractItemView::SingleSelection);
    grid_->setContextMenuPolicy(Qt::CustomContextMenu);
    grid_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({140, 400});
    v->addWidget(split, 1);

    visibleTimer_ = new QTimer(this);
    visibleTimer_->setSingleShot(true);
    visibleTimer_->setInterval(60);
    QObject::connect(visibleTimer_, &QTimer::timeout, this, [this] { requestVisible(); });
    QObject::connect(grid_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { visibleTimer_->start(); });
    QObject::connect(search_, &QLineEdit::textChanged, this, [this](const QString& t) { setQuery(t); });
    QObject::connect(folders_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item, QListWidgetItem*) {
        if (item) setFolder(item->data(kPath).toString().toStdString());
    });
    grid_->viewport()->installEventFilter(this);   // PG.11: drag a tile onto a viewport
    QObject::connect(grid_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { choose(item->data(kPath).toString().toStdString(), true); });
    QObject::connect(grid_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) { win_.openTextureProperties(item->data(kPath).toString().toStdString()); });
    QObject::connect(grid_, &QListWidget::customContextMenuRequested, this, [this](const QPoint& p) {
        QListWidgetItem* item = grid_->itemAt(p);
        if (!item) return;
        const std::string path = item->data(kPath).toString().toStdString();
        QMenu menu(this);
        menu.addAction(QStringLiteral("Apply to selection"), [this, path] { choose(path, true); });
        menu.addAction(QStringLiteral("Set as active texture"), [this, path] { choose(path, false); });
        const bool fav = std::find(favourites_.begin(), favourites_.end(), path) != favourites_.end();
        menu.addAction(fav ? QStringLiteral("Remove from favourites") : QStringLiteral("Add to favourites"), [this, path] { toggleFavourite(path); });
        menu.addAction(QStringLiteral("Properties..."), [this, path] { win_.openTextureProperties(path); });
        menu.exec(grid_->viewport()->mapToGlobal(p));
    });
    QObject::connect(&win_, &MainWindow::entityDefinitionsChanged, this, [this] { reload(); });   // the game profile was (re)loaded
    QObject::connect(&win_, &MainWindow::assetsRootChanged, this, [this] { reload(); });
    rebuildFolders();
    rebuildGrid();
}

TextureBrowserPanel::~TextureBrowserPanel() { generation_->fetch_add(1); }

void TextureBrowserPanel::reload() {
    const auto profile = win_.gameProfile();
    const std::string root = win_.assetsRoot();
    generation_->fetch_add(1);   // the files may have changed
    thumbs_.clear();
    requested_.clear();
    std::vector<std::string> list;
    if (profile && !root.empty()) list = core::listTextures(root, *profile);
    setTextures(std::move(list));
}

void TextureBrowserPanel::setTextures(std::vector<std::string> textures) {
    all_ = std::move(textures);
    favourites_ = win_.textureList("favourites");
    recent_ = win_.textureList("recent");
    const std::vector<std::string> entries = folders();
    if (std::find(entries.begin(), entries.end(), folder_) == entries.end()) folder_.clear();   // the folder is gone
    rebuildFolders();
    rebuildGrid();
}

std::vector<std::string> TextureBrowserPanel::folders() const { return tools::tex::folderEntries(all_, favourites_, recent_); }

void TextureBrowserPanel::setFolder(const std::string& folder) {
    if (folder == folder_ && !shown_.empty()) return;
    folder_ = folder;
    for (int i = 0; i < folders_->count(); ++i)
        if (folders_->item(i)->data(kPath).toString().toStdString() == folder_) {
            QSignalBlocker block(folders_);
            folders_->setCurrentRow(i);
        }
    rebuildGrid();
}

void TextureBrowserPanel::setQuery(const QString& query) {
    query_ = query.toStdString();
    if (search_->text() != query) {
        QSignalBlocker block(search_);
        search_->setText(query);
    }
    rebuildGrid();
}

bool TextureBrowserPanel::choose(const std::string& path, bool apply) {
    if (path.empty()) return false;
    win_.setActiveTexture(path);
    recent_ = tools::tex::pushRecent(recent_, path);
    win_.setTextureList("recent", recent_);
    rebuildFolders();   // the Recent entry appears with the first texture; the grid of the Recent folder is left as it is while a texture is clicked in it
    if (!apply) {
        win_.statusBar()->showMessage(QStringLiteral("Active texture: ") + qs(path), 4000);
        return true;
    }
    return win_.textureCommand("apply", {{"texture", path}});
}

void TextureBrowserPanel::toggleFavourite(const std::string& path) {
    favourites_ = tools::tex::toggled(favourites_, path);
    win_.setTextureList("favourites", favourites_);
    const std::vector<std::string> entries = folders();
    if (std::find(entries.begin(), entries.end(), folder_) == entries.end()) folder_.clear();   // the last favourite was removed while its folder was open
    rebuildFolders();
    rebuildGrid();
}

void TextureBrowserPanel::rebuildFolders() {
    QSignalBlocker block(folders_);
    folders_->clear();
    int current = 0;
    int row = 0;
    for (const std::string& f : folders()) {
        auto* item = new QListWidgetItem(qs(tools::tex::folderLabel(f)), folders_);
        item->setData(kPath, qs(f));
        if (f == folder_) current = row;
        ++row;
    }
    folders_->setCurrentRow(current);
}

void TextureBrowserPanel::rebuildGrid() {
    shown_ = tools::tex::filterTextures(all_, folder_, query_, favourites_, recent_);
    count_->setText(QString::number(shown_.size()) + QStringLiteral(" of ") + QString::number(all_.size()));
    grid_->setUpdatesEnabled(false);
    grid_->clear();
    for (const std::string& p : shown_) {
        const size_t slash = p.rfind('/');
        auto* item = new QListWidgetItem(qs(slash == std::string::npos ? p : p.substr(slash + 1)), grid_);
        item->setData(kPath, qs(p));
        item->setToolTip(qs(p) + skyNote(p));
        if (const auto it = thumbs_.find(p); it != thumbs_.end()) {
            item->setIcon(QIcon(QPixmap::fromImage(withSkyBadge(it->second.image, p))));
            item->setToolTip(qs(p) + QStringLiteral("\n%1 x %2 px").arg(it->second.width).arg(it->second.height) + skyNote(p));
        }
        item->setSizeHint(grid_->gridSize());
    }
    grid_->setUpdatesEnabled(true);
    visibleTimer_->start();
}

void TextureBrowserPanel::requestVisible() {
    const auto profile = win_.gameProfile();
    const std::string root = win_.assetsRoot();
    if (!profile || root.empty()) return;
    const QRect view = grid_->viewport()->rect().adjusted(0, -kThumb, 0, kThumb);
    for (int i = 0; i < grid_->count(); ++i) {
        QListWidgetItem* item = grid_->item(i);
        if (!view.intersects(grid_->visualItemRect(item))) continue;
        const std::string path = item->data(kPath).toString().toStdString();
        if (thumbs_.count(path) || requested_.count(path)) continue;
        requested_[path] = true;
        QThreadPool::globalInstance()->start(new ThumbJob(QPointer<TextureBrowserPanel>(this), root, profile, path, generation_, generation_->load()));
    }
}

void TextureBrowserPanel::thumbnailReady(const QString& path, const QImage& image, int width, int height) {
    const std::string p = path.toStdString();
    requested_.erase(p);
    if (image.isNull()) {   // not an image (or gone): remembered as blank so it is not asked again
        thumbs_[p] = {QImage(), 0, 0};
        return;
    }
    thumbs_[p] = {image, width, height};
    for (int i = 0; i < grid_->count(); ++i) {
        QListWidgetItem* item = grid_->item(i);
        if (item->data(kPath).toString() != path) continue;
        item->setIcon(QIcon(QPixmap::fromImage(withSkyBadge(image, p))));
        item->setToolTip(path + QStringLiteral("\n%1 x %2 px").arg(width).arg(height) + skyNote(p));
        break;
    }
}

QImage decodeThumbnail(const std::filesystem::path& root, const core::GameProfile& profile, const std::string& path, int size, int* width, int* height) {
    std::optional<core::TextureFile> file = core::readTexture(root, profile, path);
    if (!file && native::doc::isEnvSkybox(path)) {   // a skybox is six faces or one panorama in env/: show the front face
        if (auto sky = core::readSkybox(root, path); sky && !sky->images.empty()) file = std::move(sky->images[sky->images.size() == 6 ? 4 : 0]);
    }
    if (!file) return {};
    const auto img = core::decodeImage(file->bytes, file->ext);
    if (!img || img->width <= 0 || img->height <= 0 || img->rgba.size() < static_cast<size_t>(img->width) * img->height * 4) return {};
    if (width) *width = img->width;
    if (height) *height = img->height;
    const QImage full(img->rgba.data(), img->width, img->height, img->width * 4, QImage::Format_RGBA8888);
    return full.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

bool TextureBrowserPanel::eventFilter(QObject* watched, QEvent* event) {
    if (!grid_ || watched != grid_->viewport()) return QWidget::eventFilter(watched, event);
    const auto type = event->type();
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseMove && type != QEvent::MouseButtonRelease) return false;
    auto* me = static_cast<QMouseEvent*>(event);
    if (type == QEvent::MouseButtonPress) {
        dragPath_.clear();
        dragging_ = false;
        if (me->button() == Qt::LeftButton)
            if (const QListWidgetItem* item = grid_->itemAt(me->position().toPoint())) {
                dragPath_ = item->data(kPath).toString().toStdString();
                dragFrom_ = me->position().toPoint();
            }
        return false;
    }
    if (dragPath_.empty()) return false;
    if (type == QEvent::MouseMove) {
        if (!dragging_ && (me->buttons() & Qt::LeftButton) && (me->position().toPoint() - dragFrom_).manhattanLength() >= QApplication::startDragDistance()) {
            dragging_ = true;
            QGuiApplication::setOverrideCursor(Qt::DragCopyCursor);
        }
        return dragging_;
    }
    const std::string path = std::exchange(dragPath_, {});
    if (!std::exchange(dragging_, false)) return false;   // a click: itemClicked applies it
    QGuiApplication::restoreOverrideCursor();
    if (!win_.dropTexture(me->globalPosition().toPoint(), path, me->modifiers().testFlag(Qt::ShiftModifier)))
        win_.statusBar()->showMessage(QStringLiteral("Drop a texture on a brush face in a viewport"), 4000);
    return true;
}

} // namespace native::ui
