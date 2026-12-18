// ui/graph_window -- makes a floating top-level window behave like an application window (DX.8c): a minimize button and, on
// Windows, its own taskbar entry. The graph editor's floating window is its user so far.
#pragma once

class QWidget;

namespace native::ui {

/// Makes a floating top-level window behave like an application window: a minimize button, and on Windows its own taskbar entry
/// (WS_EX_APPWINDOW on the native handle). Keeps the window shown if it was shown. Safe to call again.
void makeStandaloneWindow(QWidget* top);

} // namespace native::ui
