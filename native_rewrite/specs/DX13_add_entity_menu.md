# DX.13 — "Add entity ▸" in the viewport right-click menu (spec for the executor)

Working directory: `F:\Git\mapeditor`. C++20, Qt 6 Widgets, the native editor in `native/`. Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §5.1.

## Facts about the current code

- Right-click menu: `MainWindow::buildContextMenu(vp, p)` (`native/src/ui/main_window_edit.cpp`) picks under `p`, then
  `contextEntries(hit)` returns the entries (mesh menu / surface menu / `tools::objectContextMenu(groups, hiddenCount)`), and
  `contextMenuOf(entries, vp)` turns `tools::MenuEntry` trees (label, action id, params, separator, sub) into a QMenu whose actions run
  through the registry (`registry_.run(action, env, params)`).
- Pure menu data: `native/src/tools/context_menu.{h,cpp}` (`MenuEntry`, `objectContextMenu`, `makeEntityClasses`, helpers `item`,
  `separator`).
- Actions are defined in `native/src/ui/app_actions.cpp` (see `edit.make_entity`: `ActionDef d; d.id …; d.params; d.contexts =
  {"area:viewport"}; d.enabled; d.run = [windowOf](ActionEnv& env, const Invocation& inv) {...}; add(r, std::move(d));`).
- Placement: `MainWindow::placementPoint(classname, const render::Ray* through)` (`native/src/ui/main_window_panels.cpp`) picks along the
  ray (or the ground plane y = 0) and pushes the class box out along the surface normal; `tools::addPointEntity(base, classname, origin,
  keyvalues)` (`tools/entity_edit.h`) makes a selected point entity; `applyEdit(result)` applies it as one undo step and selects
  `result.select`. `makeEntitySelected(classname)` = today's *Make entity* (brushes → entity of that class).
- Entity classes: `entityDefs_->classes` (`core::EntClass`: `name`, `kind` Point / Group, `description`).
- Grid: the viewport's `render::ViewportSettings` (`vp->rig().settings()` or the viewport settings accessor used by the status bar;
  `render::snapStep(settings)` = grid size when snapping is on, else 0). Active texture: `MainWindow::activeTexture()`.
- Tests of the menu: `native/tests/test_ui_context_menu.cpp` (offscreen `native_tests`, no viewports / no GPU; read it for the fixture).

## What to build

1. **Pure grouping** in `tools/context_menu.{h,cpp}`:
   ```cpp
   // The "Add entity" submenu: `recent` first (full names, at most 5, only names that are in `classes`), a separator, then the classes
   // grouped by the text before their FIRST '_' ("func_door_rotating" -> group "func", label "door_rotating"); a group with a single
   // class is not a submenu (the class is listed under its full name, among the groups); names without '_' are listed after the groups,
   // after a separator. Groups and labels sorted case-insensitively. Every leaf runs action "entity.add_at" with
   // params {"classname": <full name>}. Empty `classes` -> an empty vector.
   MenuEntry addEntityMenu(const std::vector<std::string>& classes, const std::vector<std::string>& recent);
   ```
   The returned entry has label "Add entity" and the items in `sub`. Leaves carry the full class name as a tooltip: add
   `std::string tooltip;` to `MenuEntry` and make `contextMenuOf` call `QAction::setToolTip` / `setStatusTip` with it (and
   `menu->setToolTipsVisible(true)`); for leaves set it to `"<full name>: <first line of the class description>"` — the description is
   passed in by the caller, so give `addEntityMenu` an optional third parameter
   `const std::function<std::string(const std::string&)>& describe = {}`.

2. **Menu placement**: in `contextEntries`, for the object menu only (not the mesh menu, not the surface menu), put
   `addEntityMenu(all class names of entityDefs_ (point and group), recentAddClasses_, describe)` followed by a separator at the TOP of
   the entries. With no entity definitions loaded, no Add entity entry.

3. **Where it lands**: in `buildContextMenu`, before building the menu, store the press ray: new private members
   `std::optional<render::Ray> addAtRay_; QPointer<render::ViewportWindow> addAtViewport_;` set from `rayAt(vp->currentView(), vp->size(), p)`
   (both in object mode; cleared in mesh mode). The new public method
   ```cpp
   // Adds an entity of `classname` where the right-click happened (`addAtRay_`), else where the active camera looks. Point class: a point
   // entity resting on the surface (placementPoint), its origin snapped to the viewport's grid on the two axes that are not the surface's
   // dominant normal axis. Group (brush) class: with brushes selected, makeEntitySelected(classname); otherwise a 1 m box brush (or
   // 4 grid cells when the grid is larger than 0.25 m) of activeTexture() in a new entity of that class, resting on the surface the same way.
   // The result is selected and is one undo step; the class goes to the front of recentAddClasses_ (max 5, no duplicates, saved in the user
   // settings key "edit/recentAddClasses" when settings exist). Returns false with a status message when nothing could be added.
   bool addEntityAt(const std::string& classname, const std::optional<render::Ray>& ray);
   ```
   - Extend `placementPoint` with an optional out parameter `render::Vec3* surfaceNormal = nullptr` (the hit normal, or (0,1,0) for the
     ground / fallback) so the snap knows the dominant axis; existing callers unchanged.
   - The brush entity: add `EditResult addBrushEntity(const BasePtr& base, const std::string& classname, const core::Vec3& min,
     const core::Vec3& max, const std::string& texture)` to `tools/entity_edit.{h,cpp}` (one entity with one `core::Brush::makeBox` brush,
     new ids via the existing `newId` helpers, selected afterwards).
   - The grid comes from the viewport the ray belongs to (`addAtViewport_`), else the active viewport, else a default
     `render::ViewportSettings{}` (grid 0.5 m, snap on) — the offscreen tests have no viewports.
   - The status bar says what happened: "Added light_point" / "Made func_door from 2 brushes" (feedback rule of plan §3.6).
   - Register the action `entity.add_at` in `app_actions.cpp`: label "Add entity here", category "Edit", params {"classname": ""},
     contexts {"area:viewport"}, enabled when a document is open and the classname is not empty, run →
     `w->addEntityAt(classname, w->takeAddAtRay())` where `takeAddAtRay()` returns and clears `addAtRay_` (so a later palette run uses
     the camera fallback).
   - `recentAddClasses_` is loaded from the settings in the constructor (when settings exist).

## Tests (doctest, offscreen `native_tests`, no visible windows)

In `native/tests/test_ui_context_menu.cpp`, names start with `add entity:`:
- grouping: {"light_point","light_spot","light_sky","func_door","func_door_rotating","logic_graph","info_player_start","transformPoint"}
  with recent {"logic_graph","missing_class"} → first leaf "logic_graph" (recent; "missing_class" dropped), then a separator, groups
  "func" (labels "door", "door_rotating"), "light" (labels "point", "sky", "spot" in that order); "info_player_start" and "logic_graph"
  listed under their full names (single-member groups); then a separator and "transformPoint"; every leaf's action is "entity.add_at"
  with the full class name in params; empty classes → empty `sub`.
- the object menu built by `contextEntries(std::nullopt)` starts with "Add entity" when definitions are loaded (load
  `native/assets` or the fixture's definitions the existing tests use) and the mesh menu has no "Add entity".
- `addEntityAt("light_point", ray)` with a ray from (2.3, 10, 4.7) straight down (no picker in offscreen tests → the ground plane):
  one undo step, one new selected entity of class light_point, origin x / z snapped to the grid (0.5 → 2.5, 4.5), y resting on y = 0
  (the class box pushed up); undo removes it; "light_point" is first in the recent list.
- `addEntityAt("func_door", ray)` with nothing selected → one new entity with one brush, selected; with two brushes selected →
  they become a func_door (today's Make entity), one undo step.
- the action `entity.add_at` exists in the registry and is enabled with a classname and a document.

Do not edit or delete existing test cases; do not edit other test files.

## Constraints

- Do not touch `render/`, shaders, `core/`, `core/assets/**`, `native_rewrite/**`, keymaps, `native/src/graph/**`.
- Do not change the existing entries of the object / mesh / surface menus (only add the new submenu + separator on top).
- Keep the file style (plain-sentence comments). Do not commit. Do not run `native_gui_tests` (it opens windows on the user's desktop).
- A full build after a `main_window.h` change takes up to ~40 min: build once you are done editing. If `native\build\mapeditor_native.exe`
  is locked (the user's editor is running), rename it to `mapeditor_native.old.exe` and build again; never kill processes.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` (full path: this machine sets NoDefaultCurrentDirectoryInExePath, so a bare batch name is not found) → exit 0
2. `native\build\native_tests.exe -sf="*test_ui_context_menu.cpp"` → exit 0
3. `native\build\native_tests.exe -tc="add entity*"` → exit 0 and at least 4 test cases ran
