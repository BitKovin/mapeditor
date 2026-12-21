// ui/sky_picker -- see sky_picker.h.
#include "ui/sky_picker.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

#include "doc/level_settings.h"
#include "ui/main_window.h"
#include "ui/texture_browser_panel.h"

namespace native::ui {

namespace {
constexpr int kSkyThumb = 128;
}

SkyPicker::SkyPicker(MainWindow& window, const std::vector<std::string>& textures, const QString& current, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("skyPicker"));
    setWindowTitle(QStringLiteral("Skybox of the level"));
    resize(560, 420);
    auto* v = new QVBoxLayout(this);
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("skyPicker:list"));
    list_->setViewMode(QListView::IconMode);
    list_->setIconSize({kSkyThumb, kSkyThumb});
    list_->setGridSize({kSkyThumb + 24, kSkyThumb + 40});
    list_->setResizeMode(QListView::Adjust);
    list_->setMovement(QListView::Static);
    v->addWidget(list_, 1);

    std::vector<std::string> boxes;
    for (const std::string& t : textures)
        if (native::doc::isEnvSkybox(t)) boxes.push_back(t);
    std::sort(boxes.begin(), boxes.end());
    const auto profile = window.gameProfile();
    const std::string root = window.assetsRoot();
    for (const std::string& path : boxes) {
        const QString full = QString::fromStdString(path);
        auto* item = new QListWidgetItem(full.section(QLatin1Char('/'), -1), list_);
        item->setData(Qt::UserRole, full);
        item->setToolTip(full);
        if (profile && !root.empty()) {
            const QImage image = decodeThumbnail(root, *profile, path, kSkyThumb);
            if (!image.isNull()) item->setIcon(QIcon(QPixmap::fromImage(image)));
        }
        if (full == current) list_->setCurrentItem(item);
    }
    if (boxes.empty()) v->addWidget(new QLabel(QStringLiteral("No skybox in env/: add images named <name>_cube (six faces or one panorama)."), this));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    v->addWidget(buttons);
    QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
    ok->setEnabled(list_->currentItem() != nullptr);
    connect(list_, &QListWidget::currentItemChanged, this, [ok](QListWidgetItem* item) { ok->setEnabled(item != nullptr); });
    connect(list_, &QListWidget::itemDoubleClicked, this, [this] { accept(); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

QString SkyPicker::chosen() const {
    const QListWidgetItem* item = list_->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

std::vector<std::string> SkyPicker::listed() const {
    std::vector<std::string> out;
    for (int i = 0; i < list_->count(); ++i) out.push_back(list_->item(i)->data(Qt::UserRole).toString().toStdString());
    return out;
}

} // namespace native::ui
