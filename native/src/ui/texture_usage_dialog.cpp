// ui/texture_usage_dialog -- see texture_usage_dialog.h.
#include "ui/texture_usage_dialog.h"

#include <QCheckBox>
#include <QCompleter>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QShowEvent>
#include <QStringListModel>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <set>

#include "tools/texture_usage.h"
#include "ui/main_window.h"
#include "ui/texture_browser_panel.h"

namespace native::ui {

TextureUsageDialog::TextureUsageDialog(MainWindow& window) : QDialog(&window), win_(window) {
    setObjectName(QStringLiteral("textureUsage"));
    setWindowTitle(QStringLiteral("Textures in the map"));
    auto* v = new QVBoxLayout(this);
    table_ = new QTableWidget(0, 4, this);
    table_->setObjectName(QStringLiteral("usage"));
    table_->setHorizontalHeaderLabels({QStringLiteral("Texture"), QStringLiteral("Faces"), QStringLiteral("Decals"), QStringLiteral("Status")});
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->verticalHeader()->setVisible(false);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    v->addWidget(table_, 2);
    unusedTitle_ = new QLabel(this);
    unusedTitle_->setObjectName(QStringLiteral("unusedTitle"));
    v->addWidget(unusedTitle_);
    unused_ = new QListWidget(this);
    unused_->setObjectName(QStringLiteral("unused"));
    v->addWidget(unused_, 1);

    auto* row = new QHBoxLayout;
    from_ = new QLineEdit(this);
    from_->setObjectName(QStringLiteral("from"));
    from_->setPlaceholderText(QStringLiteral("texture to replace (pick a row)"));
    to_ = new QLineEdit(this);
    to_->setObjectName(QStringLiteral("to"));
    to_->setPlaceholderText(QStringLiteral("with this texture"));
    auto* completer = new QCompleter(new QStringListModel(this), this);
    completer->setFilterMode(Qt::MatchContains);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    to_->setCompleter(completer);
    selectionOnly_ = new QCheckBox(QStringLiteral("Only the selection"), this);
    selectionOnly_->setObjectName(QStringLiteral("selectionOnly"));
    auto* replace = new QPushButton(QStringLiteral("Replace"), this);
    replace->setObjectName(QStringLiteral("btn:replace"));
    auto* select = new QPushButton(QStringLiteral("Select faces"), this);
    select->setObjectName(QStringLiteral("btn:select"));
    row->addWidget(from_, 1);
    row->addWidget(to_, 1);
    row->addWidget(selectionOnly_);
    row->addWidget(replace);
    row->addWidget(select);
    v->addLayout(row);
    resize(640, 560);

    connect(table_, &QTableWidget::currentCellChanged, this, [this](int r, int, int, int) {
        if (r >= 0 && table_->item(r, 0)) from_->setText(table_->item(r, 0)->text());
    });
    connect(unused_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { to_->setText(item->text()); });
    connect(replace, &QPushButton::clicked, this, [this] {
        win_.replaceMapTexture(from_->text().trimmed().toStdString(), to_->text().trimmed().toStdString(), selectionOnly_->isChecked());
    });
    connect(select, &QPushButton::clicked, this, [this] { win_.selectTextureUsers(from_->text().trimmed().toStdString()); });
    connect(&win_, &MainWindow::documentChanged, this, [this] { if (isVisible()) refresh(); });
    connect(&win_, &MainWindow::documentEdited, this, [this] { if (isVisible()) refresh(); });
}

void TextureUsageDialog::showEvent(QShowEvent* event) {
    refresh();
    QDialog::showEvent(event);
}

void TextureUsageDialog::refresh() {
    const std::vector<std::string> all = win_.textureBrowser() ? win_.textureBrowser()->textures() : std::vector<std::string>{};
    const std::vector<tools::TextureUse> used = win_.document() ? tools::textureUsage(*win_.document()) : std::vector<tools::TextureUse>{};
    const std::set<std::string> known(all.begin(), all.end());
    table_->setRowCount(static_cast<int>(used.size()));
    for (size_t i = 0; i < used.size(); ++i) {
        const int r = static_cast<int>(i);
        // without a list of the game's textures nothing can be called missing
        const bool missing = !known.empty() && !known.count(used[i].texture);
        const QString cells[4] = {QString::fromStdString(used[i].texture), QString::number(used[i].faces), used[i].decals ? QString::number(used[i].decals) : QString(),
                                  missing ? QStringLiteral("missing") : QString()};
        for (int c = 0; c < 4; ++c) table_->setItem(r, c, new QTableWidgetItem(cells[c]));
    }
    const std::vector<std::string> unused = tools::unusedTextures(used, all);
    unused_->clear();
    for (const std::string& t : unused) unused_->addItem(QString::fromStdString(t));
    unusedTitle_->setText(all.empty() ? QStringLiteral("No game folder: the textures that are not used are unknown")
                                      : QStringLiteral("Not used in this map: %1 of %2 (click one to replace with it)").arg(unused.size()).arg(all.size()));
    QStringList names;
    for (const std::string& t : all) names << QString::fromStdString(t);
    static_cast<QStringListModel*>(to_->completer()->model())->setStringList(names);
}

} // namespace native::ui
