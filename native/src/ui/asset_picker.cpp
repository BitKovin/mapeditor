// ui/asset_picker -- see asset_picker.h.
#include "ui/asset_picker.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPushButton>
#include <QVBoxLayout>

#include "tools/asset_picker_model.h"

#ifdef _WIN32
// winmm's one function used here, declared by hand: <mmsystem.h> does not compile in this build's settings.
extern "C" __declspec(dllimport) unsigned long __stdcall mciSendStringW(const wchar_t* command, wchar_t* reply, unsigned replyLength, void* callback);
#endif

namespace native::ui {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

} // namespace

AssetPicker::AssetPicker(const QString& root, const std::vector<std::string>& exts, const QString& current, QWidget* parent)
    : QDialog(parent), root_(root), browseFolder_(root), exts_(exts) {
    setWindowTitle(QStringLiteral("Pick a file from the game folder"));
    auto* layout = new QVBoxLayout(this);

    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("assetSearch"));
    search_->setPlaceholderText(QStringLiteral("Search"));
    layout->addWidget(search_);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("assetList"));
    layout->addWidget(list_);

    error_ = new QLabel(this);
    error_->setObjectName(QStringLiteral("assetError"));
    error_->setWordWrap(true);
    layout->addWidget(error_);

    auto* buttons = new QHBoxLayout;
    auto* browse = new QPushButton(QStringLiteral("Browse…"), this);
    browse->setObjectName(QStringLiteral("assetBrowse"));
    buttons->addWidget(browse);
    buttons->addStretch(1);
    play_ = new QPushButton(QStringLiteral("Play"), this);
    play_->setObjectName(QStringLiteral("assetPlay"));
    play_->setToolTip(QStringLiteral("Plays the selected sound (.wav, .mp3)"));
    play_->setAutoDefault(false);
    buttons->insertWidget(1, play_);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->addWidget(box);
    layout->addLayout(buttons);

    QObject::connect(search_, &QLineEdit::textChanged, this, [this] { refill(); });
    QObject::connect(list_, &QListWidget::currentItemChanged, this, [this] {
        stopSound();
        updatePlay();
    });
    QObject::connect(play_, &QPushButton::clicked, this, [this] {
        if (playing_) {
            stopSound();
            return;
        }
#ifdef _WIN32
        const std::wstring path = QDir::toNativeSeparators(QDir(root_).filePath(chosen())).toStdWString();
        const std::wstring open = L"open \"" + path + L"\" alias assetPreview";
        if (mciSendStringW(open.c_str(), nullptr, 0, nullptr) != 0 || mciSendStringW(L"play assetPreview", nullptr, 0, nullptr) != 0) {
            mciSendStringW(L"close assetPreview", nullptr, 0, nullptr);
            error_->setText(QStringLiteral("Windows could not play that file."));
            return;
        }
        playing_ = true;
        play_->setText(QStringLiteral("Stop"));
#endif
    });
    QObject::connect(list_, &QListWidget::itemDoubleClicked, this, [this] { accept(); });
    QObject::connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    QObject::connect(browse, &QPushButton::clicked, this, [this] {
        const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Pick a file"), browseFolder_, QString());
        if (file.isEmpty()) return;
        browseFolder_ = QFileInfo(file).absolutePath();
        const auto rel = tools::gameRelative(root_.toStdString(), file.toStdString());
        if (!rel) {
            error_->setText(QStringLiteral("That file is outside the game folder (%1). Put it under the game folder first.").arg(root_));
            return;
        }
        browsed_ = qs(*rel);
        error_->clear();
        for (int i = 0; i < list_->count(); ++i)
            if (list_->item(i)->text() == browsed_) list_->setCurrentItem(list_->item(i));
    });

    refill();
    for (int i = 0; i < list_->count(); ++i)   // the current value's item is selected and scrolled to
        if (list_->item(i)->text() == current) {
            list_->setCurrentItem(list_->item(i));
            break;
        }
    updatePlay();
}

AssetPicker::~AssetPicker() { stopSound(); }

void AssetPicker::stopSound() {
    if (!playing_) return;
#ifdef _WIN32
    mciSendStringW(L"close assetPreview", nullptr, 0, nullptr);
#endif
    playing_ = false;
    play_->setText(QStringLiteral("Play"));
}

void AssetPicker::updatePlay() {
    const QString suffix = QFileInfo(chosen()).suffix().toLower();
    play_->setEnabled(suffix == QLatin1String("wav") || suffix == QLatin1String("mp3"));
}

void AssetPicker::setBrowseFolder(const QString& folder) {
    browseFolder_ = !folder.isEmpty() && QDir(folder).exists() ? folder : root_;
}

QString AssetPicker::chosen() const {
    if (!browsed_.isEmpty()) return browsed_;
    return list_->currentItem() ? list_->currentItem()->text() : QString();
}

void AssetPicker::setSearch(const QString& text) {
    search_->setText(text);
}

void AssetPicker::refill() {
    const QString keep = !browsed_.isEmpty() ? browsed_ : (list_->currentItem() ? list_->currentItem()->text() : QString());
    list_->clear();
    for (const std::string& f : tools::listAssets(root_.toStdString(), exts_, search_->text().toStdString())) {
        auto* item = new QListWidgetItem(qs(f), list_);
        if (qs(f) == keep) list_->setCurrentItem(item);
    }
    if (root_.isEmpty()) error_->setText(QStringLiteral("No game folder is set (Settings)"));
    else error_->clear();
}

} // namespace native::ui
