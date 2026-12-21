// ui/messages_panel -- see messages_panel.h.
#include "ui/messages_panel.h"

#include <algorithm>

#include <QHBoxLayout>
#include <QListWidget>
#include <QPushButton>
#include <QStatusBar>
#include <QVBoxLayout>

#include "ui/main_window.h"

namespace native::ui {

MessagesPanel::MessagesPanel(MainWindow& window, QWidget* parent) : QWidget(parent), window_(window) {
    setObjectName(QStringLiteral("MessagesPanel"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    problems_ = new QListWidget(this);
    problems_->setObjectName(QStringLiteral("problemsList"));
    problems_->setToolTip(QStringLiteral("Problems of the map; click one to select what it is about."));
    problems_->setWordWrap(true);
    problems_->hide();
    v->addWidget(problems_, 1);
    QObject::connect(problems_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { window_.selectProblem(static_cast<size_t>(problems_->row(item))); });
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("messagesList"));
    list_->setToolTip(QStringLiteral("What the status bar said, with the time."));
    list_->setWordWrap(true);
    v->addWidget(list_, 1);
    auto* bar = new QHBoxLayout;
    auto* clear = new QPushButton(QStringLiteral("Clear"), this);
    clear->setObjectName(QStringLiteral("messagesClear"));
    QObject::connect(clear, &QPushButton::clicked, this, [this] { this->clear(); });
    bar->addStretch(1);
    bar->addWidget(clear);
    v->addLayout(bar);
    QObject::connect(window.statusBar(), &QStatusBar::messageChanged, this, [this](const QString& text) { add(text); });
}

void MessagesPanel::add(const QString& text, const QDateTime& when, bool mayMerge) {
    if (text.isEmpty() || text == lastText_) return;
    const QString row = when.toString(QStringLiteral("HH:mm:ss")) + QStringLiteral("  ") + text;
    // a reading that follows the mouse: soon after the previous message and starting like it
    int common = 0;
    while (common < text.size() && common < lastText_.size() && text[common] == lastText_[common]) ++common;
    const bool alike = common >= std::min(8, static_cast<int>(std::min(text.size(), lastText_.size())));
    const bool merge = mayMerge && alike && list_->count() > 0 && lastTime_.isValid() && lastTime_.msecsTo(when) >= 0 && lastTime_.msecsTo(when) < kMergeMs;
    if (merge) {
        list_->item(list_->count() - 1)->setText(row);
    } else {
        list_->addItem(row);
        while (list_->count() > kMaxMessages) delete list_->takeItem(0);
    }
    lastTime_ = when;
    lastText_ = text;
    list_->scrollToBottom();
}

void MessagesPanel::clear() {
    list_->clear();
    lastText_.clear();
    lastTime_ = QDateTime();
}

QStringList MessagesPanel::rows() const {
    QStringList out;
    for (int i = 0; i < list_->count(); ++i) out << list_->item(i)->text();
    return out;
}

void MessagesPanel::setProblems(const std::vector<tools::MapProblem>& problems) {
    problems_->clear();
    for (const tools::MapProblem& p : problems)
        problems_->addItem((p.error ? QStringLiteral("Error: ") : QStringLiteral("Warning: ")) + QString::fromStdString(p.message));
    problems_->setVisible(!problems.empty());
}

QStringList MessagesPanel::problemTexts() const {
    QStringList out;
    for (int i = 0; i < problems_->count(); ++i) out << problems_->item(i)->text();
    return out;
}

} // namespace native::ui
