// ui/notifications -- see notifications.h.
#include "ui/notifications.h"

#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QPushButton>
#include <QLabel>
#include <QPointer>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace native::ui {

Notifications::Notifications(QWidget* parent) : QWidget(parent, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus) {
    setObjectName(QStringLiteral("notifications"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    layout_ = new QVBoxLayout(this);
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(4);
}

void Notifications::post(const QString& text, bool error, const QRect& area, bool visible) {
    if (text.isEmpty()) return;
    ++posted_;
    auto* label = new QLabel(text, this);
    label->setAlignment(Qt::AlignCenter);
    label->setTextFormat(Qt::PlainText);
    label->setStyleSheet(error ? QStringLiteral("QLabel{background:#8a2a22;color:#fff;border-radius:6px;padding:6px 14px;}")
                               : QStringLiteral("QLabel{background:rgba(30,32,36,225);color:#eee;border-radius:6px;padding:6px 14px;}"));
    if (error) label->setToolTip(QStringLiteral("Click to close"));
    label->installEventFilter(this);
    layout_->addWidget(label, 0, Qt::AlignHCenter);
    const int id = posted_;
    toasts_.push_back({id, error, label, text, {}, {}});
    for (size_t i = 0; static_cast<int>(toasts_.size()) > kMaxShown && i < toasts_.size();) {   // the oldest plain ones go; a question stays
        if (toasts_[i].buttons.isEmpty()) dismiss(toasts_[i].id);
        else ++i;
    }
    if (!error) QTimer::singleShot(kFadeMs, this, [this, id] { dismiss(id); });
    area_ = area;
    arrange(area_);
    if (visible) show();
}

void Notifications::postChoice(const QString& text, const QStringList& buttons, std::function<void(int)> chosen, const QRect& area, bool visible) {
    ++posted_;
    const int id = posted_;
    auto* box = new QFrame(this);
    box->setStyleSheet(QStringLiteral("QFrame{background:rgba(30,32,36,235);border-radius:6px;} QLabel{color:#eee;} QPushButton{padding:3px 12px;}"));
    auto* row = new QHBoxLayout(box);
    auto* label = new QLabel(text, box);
    label->setTextFormat(Qt::PlainText);
    row->addWidget(label);
    for (int b = 0; b < buttons.size(); ++b) {
        auto* button = new QPushButton(buttons[b], box);
        QObject::connect(button, &QPushButton::clicked, this, [this, id, b] { press(id, b); });
        row->addWidget(button);
    }
    layout_->addWidget(box, 0, Qt::AlignHCenter);
    toasts_.push_back({id, false, box, text, buttons, std::move(chosen)});
    area_ = area;
    arrange(area_);
    if (visible) show();
}

void Notifications::press(int id, int button) {
    const auto it = std::find_if(toasts_.begin(), toasts_.end(), [id](const Toast& t) { return t.id == id; });
    if (it == toasts_.end()) return;
    const std::function<void(int)> chosen = it->chosen;
    dismiss(id);
    if (chosen) chosen(button);
}

bool Notifications::choose(const QString& button) {
    for (const Toast& t : toasts_)
        if (const int b = static_cast<int>(t.buttons.indexOf(button)); b >= 0) {
            press(t.id, b);
            return true;
        }
    return false;
}

void Notifications::dismiss(int id) {
    const auto it = std::find_if(toasts_.begin(), toasts_.end(), [id](const Toast& t) { return t.id == id; });
    if (it == toasts_.end()) return;
    layout_->removeWidget(it->widget);
    it->widget->hide();
    it->widget->deleteLater();
    toasts_.erase(it);
    if (toasts_.empty()) hide();
    else arrange(area_);
}

QStringList Notifications::texts() const {
    QStringList out;
    for (const Toast& t : toasts_) out << t.text;
    return out;
}

void Notifications::arrange(const QRect& area) {
    layout_->activate();
    const QSize size = layout_->sizeHint();
    setGeometry(area.center().x() - size.width() / 2, area.bottom() - size.height() - 16, size.width(), size.height());
}

bool Notifications::eventFilter(QObject* watched, QEvent* e) {
    if (e->type() == QEvent::MouseButtonPress)
        for (const Toast& t : toasts_)
            if (t.widget == watched && t.buttons.isEmpty()) {
                dismiss(t.id);
                return true;
            }
    return QWidget::eventFilter(watched, e);
}

} // namespace native::ui
