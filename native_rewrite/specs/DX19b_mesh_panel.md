# DX.19b — Mesh operations panel (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §5.4 ("Mesh operations panel"). Goal: a **Mesh** dock tab that lists every mesh
operation as a button with its key chip from the keymap, greyed when it cannot run, built from the action registry, shown
automatically when mesh mode starts.

## Facts about the current code

- Mesh actions are registered in native/src/ui/mesh_actions.cpp (`registerMeshActions`). They all have `category = "Mesh"`, and
  `contexts = {"mode:mesh"}` except `mesh.toggle` (`area:viewport`), `mesh.knife_finish` / `mesh.knife_cancel` (context
  `mesh:knife` in the keymap). `mesh.element` takes params `{"element": "vertex"|"edge"|"face"}`; `mesh.mirror` takes
  `{"axis": 0|1|2}`; `mesh.subdivide` has `variants`; `mesh.pick` is a mouse action (kind Hold / drag).
  Menu paths: `"&Mesh"` and `"&Mesh/&Select"` (select_all / none / invert / grow / shrink).
- `actions::Registry` (native/src/app/actions/registry.h): `all()`, `find(id)`, `isEnabled(def, env, params)`,
  `run(id, env, params)` (false when unknown or disabled). `ActionDef` has `label`, `description`, `menu`, `kind`, `contexts`,
  `params`, `variants` (label + params).
- `actions::Keymap::displayText(action, params)` gives "Ctrl+B" (first plain-press binding, empty if none). `MainWindow::keymap()`,
  `MainWindow::registry()`, `MainWindow::currentUiEnv()` (UiEnv with the window and the active viewport; ActionEnv{&uiEnv}),
  signals `keymapChanged()`, `selectionChanged()` (also the mesh selection and edit mode), `toolLineChanged()` (mesh element),
  `MainWindow::meshMode()`, `enterMeshMode()`, `toggleMeshMode()`, `meshElement()`.
- Docks are made in native/src/ui/main_window_panels.cpp: `make("Tool", "toolOptionsDock", toolOptionsPanel_)` (line ~124) and placed
  in `layoutToolDocks` as tabs of the Details area. Look at `ToolOptionsPanel` (ui/tool_options_panel.*) for a panel that follows
  the window with a deferred refresh and has a `refreshNow()` for tests.
- Offscreen mesh tests: native/tests/test_ui_mesh.cpp `Fixture` (a document with one box brush `w`/`b`, `selectBrush()`,
  `enterMeshMode()`), copy what you need; do not edit that file.

## What to build

1. **Pure model `native/src/ui/mesh_panel_model.{h,cpp}`** (namespace `native::ui`, no widgets; may include app/actions headers):
   `struct MeshOp { std::string action; nlohmann::json params; std::string label, group, keys, tip; };`
   `std::vector<MeshOp> meshOps(const actions::Registry& r, const actions::Keymap& k);` — every registered action whose id starts with
   `mesh.`, except `mesh.toggle`, `mesh.pick`, `mesh.knife_finish`, `mesh.knife_cancel`, in registry order. An action with
   `variants` gives one op per variant (label = the variant label without `&`, params = the variant params). `mesh.element` gives
   three ops "Vertices" / "Edges" / "Faces" with its three params; `mesh.mirror` gives "Mirror X" / "Mirror Y" / "Mirror Z".
   `label` drops `&`. `keys` = `k.displayText(action, params)` (for parameterised ops; fall back to `displayText(action)` when empty
   and the op has no params). `tip` = description. `group`:
   "Select" (mesh.element, menu `&Mesh/&Select`, mesh.proportional), "Add geometry" (extrude, inset, bevel, subdivide, fill, bridge,
   connect), "Cut" (loopcut, knife), "Clean up" (merge, dissolve, delete, mirror), "Normals" (flip, recalc, smooth, sharp), anything
   else "Other". Group order in the panel: Select, Add geometry, Cut, Clean up, Normals, Other.
2. **Panel `native/src/ui/mesh_panel.{h,cpp}`** `class MeshPanel : public QWidget` (ctor `MeshPanel(MainWindow&, QWidget* parent = nullptr)`):
   a scroll area with one titled group per group; per op a QPushButton (objectName `op:<action>` or `op:<action>:<n>` for the
   n-th op of the same action, 0-based) with text `label` and, right-aligned in the same row, a QLabel key chip (objectName
   `keys:<same suffix>`, text = `keys`, hidden when empty, styled like other key chips if the code has one, else a small framed label).
   Tool tip = tip + (keys empty ? "" : " (" + keys + ")"). Clicking runs `registry().run(action, env, params)` with
   `ActionEnv{&ui}` where `ui = window.currentUiEnv()`; when `run` returns false the status bar says
   "<label> is not available here" for 3 s. Each button is enabled when `registry().isEnabled(def, env, params)`; when not in mesh
   mode a top label "Enter mesh mode (Tab) to use these" (objectName `hint`) is shown and every button is disabled.
   Rebuild the rows on `keymapChanged`; refresh enabled states on `selectionChanged` and `toolLineChanged` (deferred with a 0 ms
   single-shot timer like ToolOptionsPanel). Public `void refreshNow();` and `QWidget* part(const QString& objectName) const;` for
   tests.
3. **Dock**: in main_window_panels.cpp `meshPanel_ = new MeshPanel(*this); meshDock_ = make("Mesh", "meshDock", meshPanel_);`, placed
   as another tab of the Details area in `layoutToolDocks` (after the Tool dock; Details stays the current tab). Members and a public
   accessor `MeshPanel* meshPanel() const` in main_window.h. When mesh mode starts (find where `enterMeshMode` succeeds), call
   `meshDock_->toggleView(true); meshDock_->setAsCurrentTab();` once per entry; leaving mesh mode does not close it.
   Add the new .cpp files to the ui module in native/CMakeLists.txt (sources are listed or globbed there; follow what it does).

## Tests (doctest, offscreen `native_tests`, no visible windows)

New file `native/tests/test_ui_mesh_panel.cpp` (add to native_tests in native/CMakeLists.txt if tests are listed); names start
with `mesh panel:`.
- Model, with the window's own registry and keymap (an offscreen `ui::MainWindow` loads both): `meshOps` contains extrude with keys
  "E", bevel with "Ctrl+B", three element ops with keys "1"/"2"/"3", three subdivide ops, three mirror ops; contains no
  `mesh.toggle` / `mesh.pick` / `mesh.knife_cancel`; every op of a `mode:mesh` action in the registry (other than the excluded) is
  listed; groups come in the stated order.
- Rebinding: `window.keymap().bindUser(b)` for `mesh.extrude` with input "Shift+E" in context `mode:mesh` after
  `unbindUser` of the "E" binding, then `window.keymapEdited()`; after `meshPanel()->refreshNow()` the chip `keys:mesh.extrude` reads
  "Shift+E". (Use `actions::makeBinding` to build the binding.)
- Enabled state: outside mesh mode every `op:` button is disabled and `hint` is visible; after selecting the box and
  `enterMeshMode()` + `refreshNow()`, `op:mesh.select_all` is enabled and the hint is hidden; the Mesh dock is open.
- Running: in mesh mode with element Faces and all faces selected (click `op:mesh.element:2`, then `op:mesh.select_all`), clicking
  `op:mesh.flip` changes the document and one `window.undo()` restores the previous version (compare the document pointer / version).

Do not edit or delete existing test cases.

## Constraints

- Do not touch `render/`, `scene/`, shaders, `core/` (including `core/assets/**`), `native_rewrite/**`, `native/assets/**`
  (the keymap preset stays as it is), `native/third_party/**`, `native/src/app/**`, `native/src/graph/**`, `native/src/tools/**`,
  `native/src/ui/mesh_actions.cpp`.
- Keep the file style (a header comment naming what the file owns, the thread, and the spec; plain-sentence comments).
  Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change system settings, environment variables or the
  registry; do not touch G:\Qwen. Never run the compiler by hand; only build_native.bat. Do not create files outside native/.
- Build once you are done editing a group of files. If `native\build\mapeditor_native.exe` is locked, rename it to
  `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` → exit 0
2. `native\build\native_tests.exe -sf="*test_ui_mesh_panel.cpp,*test_ui_mesh.cpp,*test_actions.cpp,*test_keymap_edit.cpp,*test_ui_toolbar.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "mesh panel*" 4` → exit 0
