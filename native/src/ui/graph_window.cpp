// ui/graph_window -- see graph_window.h. The Windows part needs the native handle, so <windows.h> stays in this file.
#include "ui/graph_window.h"

#include <QGuiApplication>
#include <QLatin1String>
#include <QWidget>

#ifdef _WIN32
#include <windows.h>
#endif

namespace native::ui {

// The window is changed where it stands. QWidget::setWindowFlag would destroy the native window and make a new one, and the
// viewports are native windows of the main window: moving the graph out of its tab broke them (GB.3).
void makeStandaloneWindow(QWidget* top) {
    if (!top) return;
    top->overrideWindowFlags(top->windowFlags() | Qt::WindowMinimizeButtonHint);   // recorded by Qt; nothing is recreated
#ifdef _WIN32
    if (QGuiApplication::platformName() != QLatin1String("windows")) return;
    const HWND hwnd = reinterpret_cast<HWND>(top->winId());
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
#endif
}

} // namespace native::ui
