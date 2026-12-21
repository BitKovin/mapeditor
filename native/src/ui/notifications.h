// ui/notifications -- toasts at the bottom of the active viewport (DX.5 / T14.8): what an action did, or why it did nothing, near the eye. It is a top-level window of
// its own (the viewports are native windows: a child widget cannot draw over them) that never takes the focus. A plain message fades after a few seconds, an error
// stays until it is clicked. Every toast is also in Messages (the main window adds it there).
// Thread: UI thread only.
// Spec: native_rewrite/15_DEVELOPER_EXPERIENCE.md 3.5.
#pragma once

#include <QRect>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <vector>

class QLabel;
class QVBoxLayout;

namespace native::ui {

class Notifications : public QWidget {
    Q_OBJECT
public:
    static constexpr int kFadeMs = 3000;
    static constexpr int kMaxShown = 4;

    explicit Notifications(QWidget* parent = nullptr);

    // `area` = the viewport's rectangle in screen coordinates; the window is shown only while `visible` (the main window is on screen).
    void post(const QString& text, bool error, const QRect& area, bool visible);
    // A question that stays until one of its buttons is pressed; `chosen` gets the button's index.
    void postChoice(const QString& text, const QStringList& buttons, std::function<void(int)> chosen, const QRect& area, bool visible);
    bool choose(const QString& button);   // presses the button of the oldest question that has it (tests)
    void dismiss(int id);
    QStringList texts() const;       // oldest first
    int posted() const { return posted_; }   // how many were ever posted

protected:
    bool eventFilter(QObject* watched, QEvent* e) override;   // a click on a toast dismisses it

private:
    struct Toast {
        int id = 0;
        bool error = false;
        QWidget* widget = nullptr;
        QString text;
        QStringList buttons;
        std::function<void(int)> chosen;
    };
    void press(int id, int button);
    void arrange(const QRect& area);

    QVBoxLayout* layout_ = nullptr;
    std::vector<Toast> toasts_;
    QRect area_;
    int posted_ = 0;
};

} // namespace native::ui
