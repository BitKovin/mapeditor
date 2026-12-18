# DX.8c — The graph editor as its own window (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §4.4 "Graph editor as a window" and §10 Q5. The user's answer: the graph editor is a
**separate window with a docking option**, and it must be **minimizable**.

## Facts about the current code

- The graph editor is `graph::GraphPanel` (native/src/graph/graph_panel.{h,cpp}) inside the Qt ADS dock `graphDock_`, made in
  `MainWindow::createToolDocks` (native/src/ui/main_window_panels.cpp ~line 67-119) and laid out in `layoutToolDocks` (~line 140).
  A `visibilityChanged` lambda there floats it when its area is narrower than 700 px.
- ADS floating windows (`ads::CFloatingDockContainer`, `graphDock_->floatingDockContainer()`) on Windows have
  `Qt::Window | Qt::WindowMaximizeButtonHint | Qt::WindowCloseButtonHint`: **no minimize button**, and they are owned by the main
  window, so they have **no taskbar entry**. `ads::CDockWidget` emits `topLevelChanged(bool floating)`; `setFloating()` floats it;
  `isFloating()`.
- `MainWindow::openGraph(rel)` (main_window_panels.cpp ~line 269) opens a graph file in the panel and shows the dock.
- `GraphPanel` toolbar: `button(tr("Place in level"), ...)` (graph_panel.cpp ~line 168) calls `placeInLevelNow`, which saves, uses
  the host callback `placeInLevel(levelKeyvalues())` and makes a new logic_graph entity. `levelKeyvalues()` holds the pair
  `{"graph", <path in game folder>}`. `levelSelectionChanged()` is called by the host when the level selection changes.
  `GraphPanel::changed()` is emitted on every change; `dirty()`, `filePath()` exist.
- Settings: `settings()->value(key, default)` / `setValue` (see `graph/snap` in createToolDocks).
- logic_graph entities have the key `graph` (core/assets/entities.ent). `tools::setKeyvalue(base, id, key, value)` + `applyEdit`
  make one undo step (see `MainWindow::useGraph` in native/src/ui/main_window_graphs.cpp).
- Actions: native/src/ui/app_actions.cpp (`ActionDef`, `add(r, ...)`); tests/test_keymap_edit.cpp ~line 439 lists actions allowed
  to have no key binding.

## What to build

1. **`native/src/ui/graph_window.{h,cpp}`** (namespace `native::ui`):
   ```cpp
   // Makes a floating top-level window behave like an application window: a minimize button, and on Windows its own taskbar entry
   // (WS_EX_APPWINDOW on the native handle). Keeps the window shown if it was shown. Safe to call again.
   void makeStandaloneWindow(QWidget* top);
   ```
   Use `top->setWindowFlag(Qt::WindowMinimizeButtonHint, true)` (it hides the window: show it again if it was visible). Only when
   `QGuiApplication::platformName() == "windows"`: `SetWindowLongPtrW((HWND)top->winId(), GWL_EXSTYLE, ex | WS_EX_APPWINDOW)` (read
   `ex` with `GetWindowLongPtrW`) and, if it was visible, `hide()` + `show()` so the taskbar picks it up. `<windows.h>` only in the .cpp.
2. **Window by default, docking remembered** (main_window_panels.cpp, main_window.h):
   - Replace the 700 px lambda: when the Graph dock becomes visible and is not floating, float it unless the setting `graph/docked`
     is true (default false); a new floating window gets the size in `graph/windowSize` (QSize, default 1100 × 720).
   - On `topLevelChanged(floating)`: when floating, call `makeStandaloneWindow(graphDock_->floatingDockContainer())`; store
     `graph/docked = !floating`. Store the floating window's size into `graph/windowSize` when it is docked or closed (a resize
     event filter or reading it in `topLevelChanged` is fine).
   - Public `bool graphDocked() const;` and `void setGraphDocked(bool docked);` (docked: put the dock back into the Details area
     like `layoutToolDocks` does, `addDockWidget(ads::CenterDockWidgetArea, graphDock_, detailsDock_->dockAreaWidget())`; not
     docked: `setFloating()`); both keep the setting in step.
3. **Dock / Float toggle**:
   - Action `view.graph.dock`, label "Dock / float the graph editor", category "View", menu "&View", description "Moves the graph
     editor between its own window and the dock area of the main window; the choice is remembered.", run:
     `setGraphDocked(!graphDocked())` and show the dock.
   - In the GraphPanel toolbar a button with objectName `dockButton`, text "Dock" when floating and "Float" when docked. GraphPanel
     gets host callbacks `std::function<bool()> isDocked;` and `std::function<void(bool)> setDocked;` and a public
     `void dockStateChanged();` that updates the text; MainWindow calls it on `topLevelChanged`. The button is hidden when
     `setDocked` is not set.
4. **Title**: the dock's title (`graphDock_->setWindowTitle`, which ADS also shows on the floating window) is "Graph" with no file,
   "Graph — <file name without .rgraph.json>" with a file, plus " *" when dirty; updated on `GraphPanel::changed` and after
   `openGraph`.
5. **Assign to selected**: the "Place in level" button gets objectName `placeButton`. When the level selection is exactly one
   logic_graph entity, its text is "Assign to selected" and its tooltip "Save the graph and make the selected logic_graph run it";
   otherwise it stays "Place in level". GraphPanel gets host callbacks `std::function<bool()> canAssign;` (true when one logic_graph
   is selected) and `std::function<bool(const std::string& graphPath)> assignToSelected;`, updates the button in
   `levelSelectionChanged()`, and on click in assign mode: save like `placeInLevelNow` does (same error texts), then call
   `assignToSelected` with the `graph` value of `levelKeyvalues()`. MainWindow implements it with `tools::setKeyvalue(..., "graph",
   path)` + `applyEdit` (one undo step, label "Assign graph") and the status message "Assigned <path> to <entity id>".

## Tests (doctest, offscreen `native_tests`)

New file `native/tests/test_ui_graph_window.cpp` (add it to native_tests); test names start with `graph window:`. Build the window
and the game folder like tests/test_ui_graph_picker.cpp (its `makeGame` / fixture around line 59-100; copy what you need, do not edit
that file).
- Opening a graph (`openGraph`) floats the Graph dock by default; the floating window has `Qt::WindowMinimizeButtonHint`;
  `graphDocked()` is false.
- `setGraphDocked(true)` docks it and `settings()->value("graph/docked")` is true; closing (`graphDock()->toggleView(false)`) and
  opening again keeps it docked; `setGraphDocked(false)` floats it again with the minimize hint. `runAction("view.graph.dock")`
  toggles. The `dockButton` text is "Float" when docked and "Dock" when floating.
- After `openGraph("scripts/<name>.rgraph.json")` the dock title contains `<name>`.
- With one logic_graph entity selected the `placeButton` text is "Assign to selected"; clicking it sets that entity's `graph` key
  to the open graph's path; one `undo()` restores the old value. With nothing selected the text is "Place in level".

Do not edit or delete existing test cases (the one-line allow-list addition in tests/test_keymap_edit.cpp is the exception). If an
existing test relied on the 700 px rule, report it instead of changing it.

## Constraints

- Files you may change: native/src/ui/graph_window.{h,cpp} (new), native/src/ui/main_window_panels.cpp,
  native/src/ui/main_window.h, native/src/ui/main_window_graphs.cpp, native/src/ui/app_actions.cpp,
  native/src/graph/graph_panel.{h,cpp}, native/CMakeLists.txt (add the new files only), native/tests/test_ui_graph_window.cpp (new),
  native/tests/test_keymap_edit.cpp (one allow-list entry).
- Do not touch `native/third_party/**` (no ADS changes), `render/`, `scene/`, shaders, `core/`, `native_rewrite/**`,
  `native/assets/**`, `native/src/app/**`.
- Keep the file style. Do not commit. Do not run `native_gui_tests` and never show windows outside the offscreen platform. Never kill
  processes. Do not change system settings, environment variables or the registry; do not touch G:\Qwen. Never run the compiler by
  hand; only build_native.bat. Do not create files outside native/.
- If `native\build\mapeditor_native.exe` is locked, rename it to `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` → exit 0
2. `native\build\native_tests.exe -sf="*test_ui_graph*,*test_keymap_edit.cpp,*test_actions.cpp,*test_graph*"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "graph window*" 4` → exit 0
