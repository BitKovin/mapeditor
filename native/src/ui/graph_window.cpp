// ui/graph_window -- see graph_window.h. The Windows part needs the native handle, so <windows.h> stays in this file.
#include "ui/graph_window.h"

#include <QEvent>
#include <QGuiApplication>
#include <QLatin1String>
#include <QWidget>

#ifdef _WIN32
#include <windows.h>
#endif

namespace native::ui {

namespace {

#ifdef _WIN32
// The Windows styles of the floating window. It reads the handle that is there: asking Qt for one (QWidget::winId) before the window
// exists also makes the main window's own widgets native, and those cover the viewports (GB.3).
void applyWindowStyles(QWidget* top) {
    const HWND hwnd = reinterpret_cast<HWND>(top->internalWinId());
    if (!hwnd) return;
    SetWindowLongPtrW(hwnd, GWL_STYLE, GetWindowLongPtrW(hwnd, GWL_STYLE) | WS_MINIMIZEBOX | WS_SYSMENU);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_APPWINDOW);   // a taskbar entry on later shows
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    // The taskbar reads the style when a window is shown: the window already on screen is hidden and shown again by Windows itself
    // (not by Qt, which would tell the dock it was closed, and nothing is destroyed).
    if (IsWindowVisible(hwnd)) {
        ShowWindow(hwnd, SW_HIDE);
        ShowWindow(hwnd, SW_SHOW);
    }
}

// A window that does not exist yet gets its styles when Qt shows it: Qt has created it by then and has not put it on screen.
class StyleOnShow : public QObject {
public:
    explicit StyleOnShow(QWidget* top) : QObject(top) {}
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() == QEvent::Show) {
            o->removeEventFilter(this);
            applyWindowStyles(static_cast<QWidget*>(o));
            deleteLater();
        }
        return false;
    }
};
#endif

} // namespace

// The window is changed where it stands. QWidget::setWindowFlag would destroy the native window and make a new one, and the
// viewports are native windows of the main window: moving the graph out of its tab broke them (GB.3).
void makeStandaloneWindow(QWidget* top) {
    if (!top) return;
    top->overrideWindowFlags(top->windowFlags() | Qt::WindowMinimizeButtonHint);   // recorded by Qt; nothing is recreated
#ifdef _WIN32
    if (QGuiApplication::platformName() != QLatin1String("windows")) return;
    if (top->internalWinId())
        applyWindowStyles(top);
    else
        top->installEventFilter(new StyleOnShow(top));
#endif
}

} // namespace native::ui
