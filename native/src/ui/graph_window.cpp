// ui/graph_window -- see graph_window.h. The Windows part needs the native handle, so <windows.h> stays in this file.
#include "ui/graph_window.h"

#include <QGuiApplication>
#include <QLatin1String>
#include <QWidget>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace native::ui {

void makeStandaloneWindow(QWidget* top) {
    if (!top) return;
    const bool wasVisible = top->isVisible();
    top->setWindowFlag(Qt::WindowMinimizeButtonHint, true);   // changing a window flag hides the window: show it again
    if (wasVisible) top->show();
#ifdef _WIN32
    if (QGuiApplication::platformName() != QLatin1String("windows")) return;
    const HWND hwnd = reinterpret_cast<HWND>(top->winId());
    if (!hwnd) return;
    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_APPWINDOW);
    if (wasVisible) {   // the taskbar only picks the window up when it is shown again
        top->hide();
        top->show();
    }
#endif
}

} // namespace native::ui
