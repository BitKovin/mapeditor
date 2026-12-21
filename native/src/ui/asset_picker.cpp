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
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->addWidget(box);
    layout->addLayout(buttons);

    QObject::connect(search_, &QLineEdit::textChanged, this, [this] { refill(); });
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
